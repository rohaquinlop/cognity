#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string>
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
#include "../include/function_identity.h"
#include "../include/languages.h"
#include "../include/output.h"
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

bool write_text_file(const std::string& path, const std::string& content) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out.is_open()) return false;
  out << content;
  return out.good();
}

std::string render_format(OutputFormat format,
                          const std::vector<report::Row>& rows,
                          const CLI_ARGUMENTS& args,
                          const report::DiffBaseline* baseline) {
  switch (format) {
    case OutputFormat::Csv:
      return report::render_csv(rows, args.sort, args.max_complexity_allowed,
                                args.ignore_complexity, args.detail,
                                args.failed);
    case OutputFormat::Json:
      return report::render_json(rows, args.sort, args.max_complexity_allowed,
                                 args.ignore_complexity, args.detail,
                                 args.failed);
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
  skipped.erase(tail.begin(), skipped.end());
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

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  _setmode(_fileno(stdout), _O_BINARY);
#endif
  std::vector<std::string> args = args_to_string(argv, argc);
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
    cli_helpers::print_error(
      "--explain is not implemented yet (tracked in #52)");
    return 1;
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

  {
    std::vector<std::string> requested;
    if (parsed.has_select) requested.emplace_back("--select");
    if (parsed.has_ignore) requested.emplace_back("--ignore");
    if (parsed.has_suggest_refactors && cli_args.suggest_refactors)
      requested.emplace_back("--suggest-refactors");
    if (parsed.has_fix && cli_args.fix) requested.emplace_back("--fix");
    if (parsed.has_dry_run && cli_args.dry_run)
      requested.emplace_back("--dry-run");
    if (!requested.empty()) {
      const bool touches_python =
        std::ranges::any_of(files,
                            [](const auto& f) {
                              return language_from_path(f) == Language::Python;
                            }) ||
        sourcing_report.excluded_explicit_python;
      if (touches_python) {
        cli_helpers::print_error(requested.front() +
                                 " is not implemented yet (tracked in #52)");
        return 1;
      }
    }
  }

  for (auto& path : files) path = normalize_report_path(path);

  TSParser* parser = ts_parser_new();
  std::string source_code;

  std::vector<report::Row> all_rows;
  std::vector<FileComplexity> file_entries;
  std::vector<IgnoredRow> ignored_rows;
  std::vector<RemovableRow> removable_rows;
  const unsigned int max_allowed =
    static_cast<unsigned int>(std::max(0, cli_args.max_complexity_allowed));

  for (std::string& path : files) {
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
    FileAnalysis analysis;
    try {
      analysis = analyze_file_complexity(
        source_code, parser, lang, cli_args.check_script, cli_args.no_ignore,
        collect_ignores, max_allowed);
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
    auto& functions_complexity = analysis.functions;
    report::sort_functions_stored(functions_complexity);
    for (const auto& fn : functions_complexity) {
      unsigned int line_end = fn.end_row + 1;
      if (fn.name == "<module>") line_end = count_source_lines(source_code);
      all_rows.push_back(
        report::Row{.file = path, .fn = fn, .line_end = line_end});
    }
    FileComplexity file_entry;
    file_entry.path = path;
    file_entry.file_name = report::file_name_for(path);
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

  if (to_stdout) {
    const std::string content =
      render_format(effective_formats[0], all_rows, cli_args, baseline_ptr);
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
      const std::string content =
        render_format(output.format, all_rows, cli_args, baseline_ptr);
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
                          cli_args.top, cli_args.color);
    }
  } else if (!suppress_console) {
    report::print_table(all_rows, cli_args.sort, cli_args.max_function_width,
                        cli_args.max_complexity_allowed,
                        cli_args.ignore_complexity, cli_args.quiet,
                        cli_args.detail, cli_args.failed, cli_args.plain,
                        cli_args.top, cli_args.color);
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
