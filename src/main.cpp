#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "../include/cache.h"
#include "../include/cli_arguments.h"
#include "../include/cli_helpers.h"
#include "../include/cognitive_complexity.h"
#include "../include/config.h"
#include "../include/diff.h"
#include "../include/file_operations.h"
#include "../include/fix_engine.h"
#include "../include/function_identity.h"
#include "../include/languages.h"
#include "../include/lsp_server.h"
#include "../include/output.h"
#include "../include/refactor_rules.h"
#include "../include/snapshot.h"
#include "../include/sourcing.h"

static unsigned int count_source_lines(const std::string& code) {
  unsigned int lines = 0;
  size_t i = 0;
  while (i < code.size()) {
    ++lines;
    while (i < code.size() && code[i] != '\n' && code[i] != '\r') ++i;
    if (i < code.size()) {
      if (code[i] == '\r' && i + 1 < code.size() && code[i + 1] == '\n') {
        i += 2;
      } else {
        ++i;
      }
    }
  }
  return lines;
}

namespace {

struct IgnoredRow {
  std::string path;
  unsigned int line{0};
  std::string comment;
};

struct RemovableRow {
  std::string path;
  unsigned int line{0};
  std::string comment;
  std::string function;
  unsigned int complexity{0};
};

std::string signed_delta(long long delta) {
  if (delta > 0) return "+" + std::to_string(delta);
  return std::to_string(delta);
}

struct FileState {
  std::string path;
  std::string original_path;
  Language lang{Language::Unknown};
  std::string raw;
  std::string unnormalized;
  std::string decoded;
  FileAnalysis analysis;
};

// Analysis runs on decoded UTF-8 text. Python source may keep a PEP 263
// coding cookie naming the original byte encoding; neutralize that cookie in
// the analysis copy so decode_source does not decode the UTF-8 text again.
std::string analysis_source_for(const std::string& decoded, Language lang) {
  if (lang != Language::Python) return decoded;
  std::string out = decoded;
  size_t pos = out.starts_with("\xEF\xBB\xBF") ? 3u : 0u;
  for (int line_no = 0; line_no < 2 && pos < out.size(); ++line_no) {
    size_t end = pos;
    while (end < out.size() && out[end] != '\n' && out[end] != '\r') ++end;
    size_t p = pos;
    while (p < end && (out[p] == ' ' || out[p] == '\t' || out[p] == '\f')) ++p;
    if (p < end && out[p] == '#') {
      for (size_t i = p + 1; i + 6 <= end; ++i) {
        if (out.compare(i, 6, "coding") != 0) continue;
        size_t q = i + 6;
        while (q < end && (out[q] == ' ' || out[q] == '\t')) ++q;
        if (q < end && (out[q] == ':' || out[q] == '=')) {
          out[i] = 'x';
          break;
        }
      }
    }
    if (end >= out.size()) break;
    pos = (out[end] == '\r' && end + 1 < out.size() && out[end + 1] == '\n')
            ? end + 2
            : end + 1;
  }
  return out;
}

bool write_text_file(const std::string& path, const std::string& content) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out.is_open()) return false;
  out << content;
  return out.good();
}

void attach_plans_to_functions(Language lang, const std::string& path,
                               const std::string& source,
                               std::vector<FunctionComplexity>& functions,
                               const RuleSet& rules) {
  for (auto& fn : functions) {
    fn.refactor_plans.clear();
    fn.additional_refactor_plans = 0;
  }
  RuleFileRequest request;
  request.language = lang;
  request.path = path;
  request.source = &source;
  for (const auto& fn : functions) {
    RuleFunctionTarget target;
    target.name = fn.name;
    target.is_module = fn.name == "<module>";
    target.line_start = target.is_module ? 1u : fn.row + 1;
    target.line_end = target.is_module ? 1u : fn.end_row + 1;
    target.column_start = fn.start_col + 1;
    target.complexity = fn.complexity;
    target.suppressed_rule_ids = fn.suppressed_rule_ids;
    request.functions.push_back(std::move(target));
  }
  auto results = default_rule_registry().build_plans(request, rules);
  for (auto& result : results) {
    if (result.target_index >= functions.size()) continue;
    auto& fn = functions[result.target_index];
    fn.refactor_plans = std::move(result.plans);
    fn.additional_refactor_plans = result.additional_plans;
  }
}

std::vector<RefactorPlan> plans_above_threshold(
  const std::vector<FunctionComplexity>& functions, unsigned int max_allowed) {
  std::vector<RefactorPlan> plans;
  for (const auto& fn : functions) {
    if (fn.complexity <= max_allowed) continue;
    plans.insert(plans.end(), fn.refactor_plans.begin(),
                 fn.refactor_plans.end());
  }
  return plans;
}

std::string render_format(OutputFormat format,
                          const std::vector<report::Row>& rows,
                          const CLI_ARGUMENTS& args,
                          const report::DiffBaseline* baseline,
                          bool include_plans) {
  switch (format) {
    case OutputFormat::Csv:
      return report::render_csv(rows, args.sort, args.max_complexity_allowed,
                                args.ignore_complexity, args.detail,
                                args.failed);
    case OutputFormat::Json:
      return report::render_json(rows, args.sort, args.max_complexity_allowed,
                                 args.ignore_complexity, args.detail,
                                 args.failed, include_plans);
    case OutputFormat::Gitlab:
      return report::serialize_gitlab(rows, args.max_complexity_allowed,
                                      baseline);
    case OutputFormat::Sarif:
      return report::serialize_sarif(rows, args.max_complexity_allowed,
                                     baseline);
  }
  return {};
}

bool has_format(const std::vector<OutputFormat>& formats, OutputFormat format) {
  return std::ranges::find(formats, format) != formats.end();
}

std::string normalize_report_path(const std::string& path) {
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path invocation = fs::canonical(fs::current_path(ec), ec);
  if (ec) return path;
  ec.clear();
  const fs::path absolute = fs::canonical(fs::path(path), ec);
  if (ec) return path;
  const fs::path relative = absolute.lexically_relative(invocation);
  if (relative.empty() || relative.is_absolute()) return path;
  const auto first = relative.begin();
  if (first != relative.end() && *first == "..") return path;
  return relative.generic_string();
}

void print_ignored_report(const std::vector<IgnoredRow>& ignored,
                          const SourcingReport& sourcing_report, bool no_ignore,
                          bool print_summary) {
  if (print_summary) {
    if (ignored.empty()) {
      std::cout << "No ignore comments found.\n";
    } else {
      for (const auto& row : ignored)
        std::cout << report::escape_controls(row.path) << ':' << row.line
                  << "  " << report::escape_controls(row.comment) << '\n';
      std::cout << "Found " << ignored.size() << " suppressed location(s).\n";
      if (no_ignore) std::cout << "(all markers ignored due to --no-ignore)\n";
    }
  }
  if (sourcing_report.ignored_files.empty()) {
    if (print_summary)
      std::cout << "No Python files were skipped by .gitignore, .ignore, or "
                   "hidden-path rules.\n";
    return;
  }
  if (!print_summary) return;
  std::vector<std::string> skipped = sourcing_report.ignored_files;
  std::ranges::sort(skipped);
  auto tail = std::ranges::unique(skipped);
  skipped.erase(tail.begin(), tail.end());
  std::cout << skipped.size()
            << " Python file(s) were skipped by .gitignore, .ignore, or "
               "hidden-path rules:\n";
  for (const auto& path : skipped)
    std::cout << "  " << report::escape_controls(path) << '\n';
}

bool write_ignored_json(const std::vector<IgnoredRow>& ignored,
                        const CLI_ARGUMENTS& args,
                        const std::string& invocation, std::string& saved_path,
                        std::string& error) {
  if (ignored.empty()) return true;
  std::vector<report::ResolvedOutput> resolved;
  const std::string output = args.output == "-" ? std::string() : args.output;
  if (!report::resolve_output_paths({OutputFormat::Json}, output, invocation,
                                    resolved, error))
    return false;
  std::filesystem::path dir =
    std::filesystem::path(resolved[0].path).parent_path();
  if (dir.empty()) dir = ".";
  saved_path = (dir / "complexipy-ignored.json").string();
  std::string json = "[\n";
  for (size_t i = 0; i < ignored.size(); ++i) {
    const auto& row = ignored[i];
    if (i > 0) json += ",\n";
    json += "  {\n    \"comment\": ";
    report::append_json_string(json, row.comment);
    json += ",\n    \"line\": " + std::to_string(row.line);
    json += ",\n    \"path\": ";
    report::append_json_string(json, row.path);
    json += "\n  }";
  }
  json += "\n]\n";
  if (!write_text_file(saved_path, json)) {
    error = "Failed to write ignored locations to " + saved_path;
    return false;
  }
  return true;
}

std::optional<int> run_explain(const std::string& rule_id) {
  const auto& registry = default_rule_registry();
  const auto metadata = registry.metadata(rule_id);
  if (!metadata.has_value()) {
    std::vector<std::string> ids = registry.registered_rule_ids();
    std::ranges::sort(ids);
    std::string valid;
    for (size_t i = 0; i < ids.size(); ++i) {
      if (i > 0) valid += ", ";
      valid += ids[i];
    }
    cli_helpers::print_error("Unknown rule id '" +
                             report::escape_controls(rule_id) +
                             "'; valid rule ids: " + valid);
    return 1;
  }
  std::cout << metadata->id << ": " << metadata->name << '\n'
            << "Category: " << rule_category_name(metadata->category) << '\n'
            << "Applicability: " << applicability_name(metadata->applicability)
            << '\n'
            << "Description: " << metadata->description << '\n'
            << "Documentation: " << metadata->doc_url << '\n';
  return 0;
}

struct FixTarget {
  size_t state_index{0};
  std::string display;
  std::string path;
  Language lang{Language::Unknown};
  std::string text;
  std::string unnormalized;
  std::string normalized;
  std::vector<RefactorPlan> plans;
  bool changed{false};
  bool wrote{false};
  LineMap line_map{0};
  std::set<std::tuple<std::string, unsigned int, unsigned int>> reported_skips;
};

void register_report_line_map(LineMap& map, const FixReport& report) {
  struct EditInfo {
    unsigned int line_start;
    unsigned int removed;
    unsigned int added;
  };
  std::vector<EditInfo> edits;
  for (const auto& fix : report.applied) {
    for (const auto& insertion : fix.insertions) {
      edits.push_back(EditInfo{
        .line_start = insertion.before_line,
        .removed = 0,
        .added = insertion.text.empty() ? 0u : line_count_of(insertion.text),
      });
    }
    edits.push_back(EditInfo{
      .line_start = fix.line_start,
      .removed = fix.line_end - fix.line_start + 1,
      .added = fix.replacement.empty() ? 0u : line_count_of(fix.replacement),
    });
  }
  std::ranges::stable_sort(edits, [](const EditInfo& a, const EditInfo& b) {
    if (a.line_start != b.line_start) return a.line_start < b.line_start;
    return a.removed < b.removed;
  });
  for (auto& edit : std::views::reverse(edits))
    map.register_edit(edit.line_start, edit.removed, edit.added);
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  _setmode(_fileno(stdout), _O_BINARY);
#endif
  std::vector<std::string> args = args_to_string(argv, argc);
  if (!args.empty() && args.front() == "lsp") return run_lsp_server();
  CLI_PARSE_RESULT parsed;
  try {
    parsed = parse_arguments_relaxed(args);
  } catch (const std::invalid_argument& e) {
    cli_helpers::print_error(e.what());
    return 2;
  }

  if (parsed.has_help && parsed.args.show_help) {
    cli_helpers::print_usage();
    return 0;
  }

  if (parsed.has_version && parsed.args.show_version) {
    cli_helpers::print_version();
    return 0;
  }

  if (parsed.has_explain) {
    const auto code = run_explain(parsed.args.explain);
    if (code.has_value()) return *code;
  }
  ConfigLoadOptions load_options;
  load_options.isolated = parsed.has_isolated && parsed.args.isolated;
  if (parsed.has_config) load_options.config_path = parsed.args.config_path;

  // Resolve config + CLI (CLI overrides) and validate config values.
  ConfigResolutionResult resolution = resolve_config(".", load_options, parsed);
  for (const auto& warning : resolution.warnings) {
    std::cerr << "Warning: " << report::escape_controls(warning) << '\n';
  }
  if (!resolution.ok) {
    cli_helpers::print_error(resolution.error);
    return 1;
  }
  CLI_ARGUMENTS cli_args = resolution.args;

  if (!cli_args.explain.empty()) {
    const auto code = run_explain(cli_args.explain);
    if (code.has_value()) return *code;
  }

  if (cli_args.paths.empty()) {
    cli_helpers::print_error(
      "expected at least one path (via CLI or cognity.toml)");
    return 1;
  }

  const bool has_new_formats = !cli_args.output_formats.empty();
  if (has_new_formats && cli_args.output == "-" &&
      cli_args.output_formats.size() != 1) {
    cli_helpers::print_error(
      "--output - writes one report to stdout, so select exactly one "
      "--output-format.");
    return 1;
  }
  const bool legacy_json = !has_new_formats && cli_args.output_json;
  const bool legacy_csv =
    !has_new_formats && !cli_args.output_json && cli_args.output_csv;
  std::vector<OutputFormat> effective_formats = cli_args.output_formats;
  if (legacy_json)
    effective_formats = {OutputFormat::Json};
  else if (legacy_csv)
    effective_formats = {OutputFormat::Csv};
  const bool legacy_stdout = legacy_json || legacy_csv;
  const bool to_stdout = (has_new_formats && cli_args.output == "-" &&
                          cli_args.output_formats.size() == 1) ||
                         legacy_stdout;
  const bool suppress_console = cli_args.quiet || to_stdout;
  const bool collect_ignores = cli_args.report_ignored || !suppress_console;
  const bool do_fix = cli_args.fix || cli_args.dry_run;

  const auto& rule_registry = default_rule_registry();
  const auto known_rules = rule_registry.registered_rules();
  auto [rule_set, unknown_rules] =
    RuleSet::resolve(cli_args.select, cli_args.ignore, known_rules);
  for (const auto& unknown : unknown_rules)
    std::cerr << "Warning: "
              << report::escape_controls(unknown_rule_warning(unknown)) << '\n';
  if (!rule_set.has_active_rule(rule_registry.registered_rule_ids()))
    std::cerr << "Warning: "
              << report::escape_controls(std::string(no_active_rule_warning()))
              << '\n';

  SourcingReport sourcing_report;
  std::vector<std::string> files;
  collect_source_files(cli_args.paths, cli_args.languages, cli_args.excludes,
                       files, cli_args.force_exclude, &sourcing_report,
                       cli_args.report_ignored);
  std::vector<std::string> effective_paths = cli_args.paths;
  if (cli_args.force_exclude)
    effective_paths =
      without_excluded_explicit_files(cli_args.paths, cli_args.excludes, ".");
  bool had_failure = false;
  for (const auto& missing : sourcing_report.missing_inputs) {
    cli_helpers::print_error(
      "Failed to process " + missing +
      " - Please check file/folder exists or check syntax");
    had_failure = true;
  }
  const bool only_ignored_files = files.empty() && cli_args.report_ignored &&
                                  !sourcing_report.ignored_files.empty();
  const bool excluded_empty = files.empty() && cli_args.force_exclude &&
                              sourcing_report.excluded_explicit_file;
  if (files.empty() && !excluded_empty && !only_ignored_files) {
    if (sourcing_report.missing_inputs.empty())
      cli_helpers::print_error("No matching source files found");
    return 1;
  }

  std::vector<std::string> original_files = files;
  for (size_t i = 0; i < files.size(); ++i)
    files[i] = normalize_report_path(original_files[i]);

  TSParser* parser = ts_parser_new();
  std::string source_code;
  std::vector<FileState> file_states;
  std::vector<IgnoredRow> ignored_rows;
  std::vector<RemovableRow> removable_rows;
  const unsigned int max_allowed =
    static_cast<unsigned int>(std::max(0, cli_args.max_complexity_allowed));

  for (size_t file_index = 0; file_index < files.size(); ++file_index) {
    std::string& path = files[file_index];
    const std::string& original_path = original_files[file_index];
    Language lang = language_from_path(path);
    const LanguageInfo* info = language_info(lang);
    if (info == nullptr) continue;
    ts_parser_set_language(parser, info->grammar(path));
    try {
      source_code = load_file_content(path);
    } catch (const std::runtime_error& e) {
      cli_helpers::print_error(e.what());
      had_failure = true;
      continue;
    }
    SourceDecoding decoding;
    try {
      decoding = decode_source_pair(source_code, lang);
    } catch (const std::runtime_error& e) {
      cli_helpers::print_error("Failed to process " + path + ": " + e.what());
      had_failure = true;
      continue;
    }
    const std::string& decoded = decoding.normalized;
    FileAnalysis analysis;
    try {
      analysis = analyze_file_complexity(
        analysis_source_for(decoded, lang), parser, lang, cli_args.check_script,
        cli_args.no_ignore, collect_ignores, max_allowed);
    } catch (const std::runtime_error& e) {
      cli_helpers::print_error("Failed to process " + path + ": " + e.what());
      had_failure = true;
      continue;
    }
    if (collect_ignores) {
      for (const auto& loc : analysis.ignored_locations)
        ignored_rows.push_back(
          IgnoredRow{.path = path, .line = loc.line, .comment = loc.comment});
      for (const auto& rem : analysis.removable_ignores)
        removable_rows.push_back(RemovableRow{.path = path,
                                              .line = rem.line,
                                              .comment = rem.comment,
                                              .function = rem.function,
                                              .complexity = rem.complexity});
    }
    if (cli_args.suggest_refactors || do_fix)
      attach_plans_to_functions(lang, path, decoded, analysis.functions,
                                rule_set);
    file_states.push_back(FileState{.path = path,
                                    .original_path = original_path,
                                    .lang = lang,
                                    .raw = source_code,
                                    .unnormalized = std::move(decoding.decoded),
                                    .decoded = std::move(decoding.normalized),
                                    .analysis = std::move(analysis)});
  }

  std::string fix_console;
  const bool has_rule_provider = std::ranges::any_of(
    file_states,
    [&](const FileState& state) { return rule_registry.supports(state.lang); });
  if (do_fix && has_rule_provider) {
    const bool dry_run = cli_args.dry_run;
    const bool fix_color =
      cli_args.color == ColorMode::Yes && !cli_args.plain && !cli_args.quiet;
    std::error_code root_ec;
    const std::string invocation_root =
      std::filesystem::current_path(root_ec).string();
    std::vector<FixTarget> targets;
    for (size_t i = 0; i < file_states.size(); ++i) {
      auto& state = file_states[i];
      auto plans = plans_above_threshold(state.analysis.functions, max_allowed);
      if (plans.empty()) continue;
      std::string raw_text;
      std::string read_error;
      if (!read_fix_target_file(state.original_path, invocation_root, raw_text,
                                read_error)) {
        cli_helpers::print_error("Failed to read " + state.path + ": " +
                                 read_error);
        had_failure = true;
        continue;
      }
      if (raw_text != state.raw) {
        cli_helpers::print_error(
          "Failed to read " + state.path +
          ": the file changed on disk since cognity read it");
        had_failure = true;
        continue;
      }
      FixTarget target;
      target.state_index = i;
      target.display = state.path;
      target.path = state.original_path;
      target.lang = state.lang;
      target.text = std::move(raw_text);
      target.unnormalized = state.unnormalized;
      target.normalized = state.decoded;
      target.plans = std::move(plans);
      target.line_map = LineMap(line_count_of(target.text));
      targets.push_back(std::move(target));
    }

    std::vector<std::string> parts;
    bool applied_any = false;
    for (unsigned int pass = 0; pass < 8; ++pass) {
      bool changed = false;
      for (auto& target : targets) {
        if (target.plans.empty()) continue;
        const std::string before = target.text;
        SourceValidator validator = [&](const std::string& patched) {
          try {
            return source_parses(decode_source(patched, target.lang),
                                 target.lang);
          } catch (const std::runtime_error&) {
            return false;
          }
        };
        FixReport report = apply_fixes_to_raw_source(
          target.text, target.unnormalized, target.normalized, target.lang,
          target.plans, validator);
        std::vector<SkippedFix> filtered_skips;
        for (const auto& skipped : report.skipped) {
          const auto span =
            target.line_map.original_span(skipped.line_start, skipped.line_end);
          const auto key =
            std::make_tuple(skipped.rule_id, span.first, span.second);
          if (target.reported_skips.insert(key).second)
            filtered_skips.push_back(skipped);
        }
        report.skipped = std::move(filtered_skips);

        if (report.applied.empty()) {
          if (!dry_run) {
            const std::string summary = format_fix_summary(
              target.display, report, fix_color, target.line_map);
            if (!summary.empty()) parts.push_back(summary);
          }
          target.plans.clear();
          continue;
        }
        if (!dry_run) {
          std::string write_error;
          if (!write_fix_target_file(target.path, invocation_root, target.text,
                                     report.patched, write_error)) {
            cli_helpers::print_error("Failed to write " + target.display +
                                     ": " + write_error);
            had_failure = true;
            target.plans.clear();
            continue;
          }
          target.wrote = true;
        }
        applied_any = true;
        changed = true;
        target.changed = true;
        if (pass > 0) parts.push_back(fix_pass_label(pass + 1, fix_color));
        parts.push_back(
          format_fix_diff(target.display, target.text, report, fix_color));
        if (!dry_run) {
          const std::string summary = format_fix_summary(
            target.display, report, fix_color, target.line_map);
          if (!summary.empty()) parts.push_back(summary);
        }
        register_report_line_map(target.line_map, report);
        target.text = report.patched;
        (void)before;
      }
      if (!changed) break;
      for (auto& target : targets) {
        if (!target.changed) continue;
        try {
          ts_parser_set_language(
            parser, language_info(target.lang)->grammar(target.display));
          SourceDecoding decoding =
            decode_source_pair(target.text, target.lang);
          const std::string& decoded_text = decoding.normalized;
          FileAnalysis fresh = analyze_file_complexity(
            analysis_source_for(decoded_text, target.lang), parser, target.lang,
            cli_args.check_script, cli_args.no_ignore, false, max_allowed);
          attach_plans_to_functions(target.lang, target.display, decoded_text,
                                    fresh.functions, rule_set);
          target.plans = plans_above_threshold(fresh.functions, max_allowed);
          target.unnormalized = std::move(decoding.decoded);
          target.normalized = decoding.normalized;
        } catch (const std::runtime_error&) {
          target.plans.clear();
        }
        target.changed = false;
      }
    }
    if (!applied_any) parts.emplace_back(no_fixes_output());
    for (size_t i = 0; i < parts.size(); ++i) {
      if (i > 0) fix_console.push_back('\n');
      fix_console += parts[i];
    }

    if (!dry_run) {
      for (auto& target : targets) {
        if (!target.wrote) continue;
        auto& state = file_states[target.state_index];
        state.raw = target.text;
        try {
          SourceDecoding decoding = decode_source_pair(state.raw, state.lang);
          state.unnormalized = std::move(decoding.decoded);
          state.decoded = std::move(decoding.normalized);
          ts_parser_set_language(
            parser, language_info(state.lang)->grammar(state.path));
          FileAnalysis fresh = analyze_file_complexity(
            analysis_source_for(state.decoded, state.lang), parser, state.lang,
            cli_args.check_script, cli_args.no_ignore, collect_ignores,
            max_allowed);
          if (cli_args.suggest_refactors)
            attach_plans_to_functions(state.lang, state.path, state.decoded,
                                      fresh.functions, rule_set);
          if (collect_ignores) {
            auto erase_path = [&](auto& rows) {
              auto tail = std::ranges::remove_if(
                rows, [&](const auto& row) { return row.path == state.path; });
              rows.erase(tail.begin(), tail.end());
            };
            erase_path(ignored_rows);
            erase_path(removable_rows);
            for (const auto& loc : fresh.ignored_locations)
              ignored_rows.push_back(IgnoredRow{
                .path = state.path, .line = loc.line, .comment = loc.comment});
            for (const auto& rem : fresh.removable_ignores)
              removable_rows.push_back(
                RemovableRow{.path = state.path,
                             .line = rem.line,
                             .comment = rem.comment,
                             .function = rem.function,
                             .complexity = rem.complexity});
          }
          state.analysis = std::move(fresh);
        } catch (const std::runtime_error& e) {
          cli_helpers::print_error("Failed to process " + state.path + ": " +
                                   e.what());
          had_failure = true;
        }
      }
    }
  }

  std::vector<report::Row> all_rows;
  std::vector<FileComplexity> file_entries;
  for (auto& state : file_states) {
    auto& functions_complexity = state.analysis.functions;
    report::sort_functions_stored(functions_complexity);
    for (const auto& fn : functions_complexity) {
      unsigned int line_end = fn.end_row + 1;
      if (fn.name == "<module>") line_end = count_source_lines(state.raw);
      all_rows.push_back(
        report::Row{.file = state.path, .fn = fn, .line_end = line_end});
    }
    FileComplexity file_entry;
    file_entry.path = state.path;
    file_entry.file_name = report::file_name_for(state.path);
    file_entry.functions = functions_complexity;
    file_entries.push_back(std::move(file_entry));
  }

  std::ranges::sort(ignored_rows, [](const IgnoredRow& a, const IgnoredRow& b) {
    if (a.path != b.path) return a.path < b.path;
    return a.line < b.line;
  });
  std::ranges::sort(removable_rows,
                    [](const RemovableRow& a, const RemovableRow& b) {
                      if (a.path != b.path) return a.path < b.path;
                      return a.line < b.line;
                    });

  const std::string snapshot_path = "./complexipy-snapshot.json";
  SnapshotEvaluation snap = evaluate_snapshot(
    cli_args.snapshot_create, cli_args.snapshot_ignore, !cli_args.dry_run,
    snapshot_path, max_allowed, file_entries);
  if (!snap.error.empty()) {
    cli_helpers::print_error(snap.error);
    ts_parser_delete(parser);
    return 1;
  }

  std::string diff_ref = cli_args.diff;
  std::string diff_only_ref = cli_args.diff_only;
  const bool both_diff_flags = (!diff_ref.empty() && !diff_only_ref.empty()) ||
                               (parsed.has_diff && parsed.has_diff_only);
  if (both_diff_flags) {
    std::cerr << "Warning: --diff and --diff-only both set. Using --diff-only "
                 "(visual only, no enforcement).\n";
  }
  if (cli_args.staged && diff_ref.empty() && diff_only_ref.empty())
    diff_ref = "HEAD";
  if ((parsed.has_diff_only || !diff_only_ref.empty()) &&
      (parsed.has_diff || !diff_ref.empty()))
    diff_ref.clear();
  const bool enforce_diff = !diff_ref.empty();
  const bool has_diff = !diff_ref.empty() || !diff_only_ref.empty();
  DiffResult diff_result;
  if (has_diff) {
    DiffOptions options;
    options.invocation_path = ".";
    options.git_ref = !diff_ref.empty() ? diff_ref : diff_only_ref;
    options.staged = cli_args.staged;
    options.enforce = enforce_diff;
    options.max_complexity_allowed = max_allowed;
    options.no_ignore = cli_args.no_ignore;
    options.paths = effective_paths;
    options.excludes = cli_args.excludes;
    options.languages = cli_args.languages;
    diff_result = compute_run_diff(file_entries, options);
    for (const auto& warning : diff_result.warnings)
      std::cerr << "Warning: " << report::escape_controls(warning) << '\n';
    if (diff_result.staged_unavailable) {
      std::cerr
        << "Warning: --staged requires a git repository; skipping the staged "
           "diff, so the threshold does not decide the exit code.\n";
    }
  }

  std::map<std::tuple<std::string, std::string, unsigned int>, std::string>
    row_keys;
  for (const auto& file : file_entries) {
    const auto keys = identity::function_keys(file.functions);
    for (std::size_t i = 0; i < file.functions.size(); ++i) {
      row_keys[{file.path, file.functions[i].name, file.functions[i].row}] =
        keys[i];
    }
  }
  std::optional<std::set<std::pair<std::string, std::string>>> diff_failures;
  if (diff_result.has_verdicts &&
      diff_result.verdicts.size() == diff_result.report.entries.size()) {
    std::set<std::pair<std::string, std::string>> failures;
    for (std::size_t i = 0; i < diff_result.verdicts.size(); ++i) {
      if (diff_result.verdicts[i].kind == VerdictKind::Fails) {
        failures.insert({diff_result.report.entries[i].file_path,
                         diff_result.report.entries[i].func_name});
      }
    }
    diff_failures = std::move(failures);
  }
  std::optional<SnapshotMap> active_snapshot;
  if (snap.should_run && snap.active_map.has_value())
    active_snapshot = snap.active_map;

  std::optional<PreviousFunctions> previous_functions;
  if (!cli_args.dry_run && !file_entries.empty()) {
    std::optional<std::string> cache_dir;
    if (!cli_args.cache_dir.empty()) cache_dir = cli_args.cache_dir;
    previous_functions = remember_previous_functions(".", effective_paths,
                                                     file_entries, cache_dir);
  }

  bool display_ok = true;
  for (auto& row : all_rows) {
    const auto key_it = row_keys.find({row.file, row.fn.name, row.fn.row});
    const std::string key =
      key_it == row_keys.end() ? row.fn.name : key_it->second;
    row.identity_key = key;
    const std::string file_name = report::file_name_for(row.file);
    const bool over =
      std::cmp_greater(row.fn.complexity, cli_args.max_complexity_allowed);
    bool passes = false;
    if (diff_failures.has_value()) {
      if (diff_failures->contains({row.file, key})) {
        passes = false;
      } else if (!active_snapshot.has_value() || !over) {
        passes = true;
      } else {
        const auto it =
          active_snapshot->find(SnapshotKey{row.file, file_name, key});
        passes =
          it != active_snapshot->end() && row.fn.complexity <= it->second;
      }
    } else if (!over) {
      passes = true;
    } else if (active_snapshot.has_value()) {
      const auto it =
        active_snapshot->find(SnapshotKey{row.file, file_name, key});
      passes = it != active_snapshot->end() && row.fn.complexity <= it->second;
    }
    row.passing = passes;
    if (!passes) display_ok = false;
    if (previous_functions.has_value() && over) {
      const PreviousFunctions& previous = *previous_functions;
      const auto it = previous.find({row.file, file_name, row.fn.name});
      if (it == previous.end()) {
        row.delta_note =
          " (new, \xCE\x94 = +" + std::to_string(row.fn.complexity) + ")";
      } else if (it->second != row.fn.complexity) {
        const long long delta = static_cast<long long>(row.fn.complexity) -
                                static_cast<long long>(it->second);
        row.delta_note = " (last: " + std::to_string(it->second) +
                         ", \xCE\x94 = " + signed_delta(delta) + ")";
      }
    }
  }

  std::optional<report::DiffBaseline> diff_baseline;
  if (diff_result.report_available && has_diff) {
    report::DiffBaseline baseline;
    if (diff_result.has_verdicts &&
        diff_result.verdicts.size() == diff_result.report.entries.size()) {
      for (std::size_t i = 0; i < diff_result.report.entries.size(); ++i) {
        const auto& entry = diff_result.report.entries[i];
        if (!entry.new_complexity.has_value()) continue;
        std::optional<unsigned int> previous = entry.old_complexity;
        if (diff_result.verdicts[i].kind == VerdictKind::Replaces)
          previous =
            diff_result.report.entries[diff_result.verdicts[i].replaces_index]
              .old_complexity;
        baseline.complexities[{entry.file_path, entry.func_name}] = previous;
      }
    } else if (diff_result.report_available) {
      for (const auto& entry : diff_result.report.entries) {
        if (!entry.new_complexity.has_value()) continue;
        baseline.complexities[{entry.file_path, entry.func_name}] =
          entry.old_complexity;
      }
    }
    if (enforce_diff) {
      std::set<std::pair<std::string, std::string>> failing;
      for (const auto& row : all_rows) {
        if (row.passing.has_value() && !*row.passing)
          failing.insert({row.file, row.identity_key});
      }
      baseline.failing = std::move(failing);
    }
    diff_baseline = std::move(baseline);
  }
  const report::DiffBaseline* baseline_ptr =
    diff_baseline.has_value() ? &*diff_baseline : nullptr;

  const bool paths_ok = !had_failure;
  const bool snapshot_ok = snap.snapshot_ok;
  const bool diff_ok = !diff_result.has_verdicts || diff_result.diff_ok;
  int exit_code = 0;
  if (enforce_diff) {
    exit_code = (diff_ok && paths_ok && snapshot_ok) ? 0 : 1;
  } else {
    exit_code =
      ((display_ok || cli_args.ignore_complexity) && snapshot_ok && paths_ok)
        ? 0
        : 1;
  }

  const bool show_plans = cli_args.suggest_refactors && !cli_args.dry_run;

  if (to_stdout) {
    const std::string content = render_format(
      effective_formats[0], all_rows, cli_args, baseline_ptr, show_plans);
    std::cout << content;
  } else if (has_new_formats) {
    std::vector<report::ResolvedOutput> resolved;
    std::string error;
    if (!report::resolve_output_paths(effective_formats, cli_args.output, ".",
                                      resolved, error)) {
      cli_helpers::print_error(error);
      ts_parser_delete(parser);
      return 1;
    }
    for (const auto& output : resolved) {
      const std::string content = render_format(
        output.format, all_rows, cli_args, baseline_ptr, show_plans);
      if (!write_text_file(output.path, content)) {
        cli_helpers::print_error("Failed to write report to " + output.path);
        ts_parser_delete(parser);
        return 1;
      }
      std::cout << "Results saved at " << report::escape_controls(output.path)
                << '\n';
    }
    if (!suppress_console) {
      report::print_table(all_rows, cli_args.sort, cli_args.max_function_width,
                          cli_args.max_complexity_allowed,
                          cli_args.ignore_complexity, cli_args.quiet,
                          cli_args.detail, cli_args.failed, cli_args.plain,
                          cli_args.top, cli_args.color, show_plans);
    }
  } else if (!suppress_console) {
    report::print_table(all_rows, cli_args.sort, cli_args.max_function_width,
                        cli_args.max_complexity_allowed,
                        cli_args.ignore_complexity, cli_args.quiet,
                        cli_args.detail, cli_args.failed, cli_args.plain,
                        cli_args.top, cli_args.color, show_plans);
  }

  if (!suppress_console && !fix_console.empty()) {
    std::cout << fix_console << '\n';
  }

  if (cli_args.report_ignored) {
    print_ignored_report(ignored_rows, sourcing_report, cli_args.no_ignore,
                         !suppress_console);
    if (has_format(effective_formats, OutputFormat::Json)) {
      std::string saved_path;
      std::string error;
      if (!write_ignored_json(ignored_rows, cli_args, ".", saved_path, error)) {
        cli_helpers::print_error(error);
        ts_parser_delete(parser);
        return 1;
      }
      if (!saved_path.empty()) {
        const std::string message = "Ignored locations saved at " + saved_path;
        if (to_stdout)
          std::cerr << report::escape_controls(message) << '\n';
        else
          std::cout << report::escape_controls(message) << '\n';
      }
    }
  }

  if (!suppress_console && !removable_rows.empty()) {
    std::cout << "\nThe following ignore comment(s) are no longer necessary "
                 "(complexity is within the allowed limit) and can be "
                 "removed:\n";
    for (const auto& row : removable_rows) {
      std::cout << report::escape_controls(row.path) << ':' << row.line
                << "  function=" << report::escape_controls(row.function)
                << " complexity=" << row.complexity << "  "
                << report::escape_controls(row.comment) << '\n';
    }
  }

  if (!suppress_console && snap.should_run) {
    if (snap.messages.empty()) {
      std::cout << "Snapshot watermark passed. Baseline stored at "
                << report::escape_controls(snapshot_path) << '\n';
    } else {
      for (const auto& message : snap.messages) {
        std::cout << "Snapshot watermark: " << report::escape_controls(message)
                  << '\n';
      }
    }
  }
  if (!suppress_console && diff_result.report_available) {
    std::cout << render_diff(diff_result) << '\n';
  }

  ts_parser_delete(parser);

  return exit_code;
}
