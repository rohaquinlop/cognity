#include <algorithm>
#include <atomic>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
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
#include "../include/compatibility.h"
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

bool replace_coding_cookie_marker(std::string& out, size_t begin, size_t end) {
  for (size_t i = begin; i + 6 <= end; ++i) {
    if (out.compare(i, 6, "coding") != 0) continue;
    size_t q = i + 6;
    while (q < end && (out[q] == ' ' || out[q] == '\t')) ++q;
    if (q < end && (out[q] == ':' || out[q] == '=')) {
      out[i] = 'x';
      return true;
    }
  }
  return false;
}

void neutralize_coding_cookie_line(std::string& out, size_t begin, size_t end) {
  size_t p = begin;
  while (p < end && (out[p] == ' ' || out[p] == '\t' || out[p] == '\f')) ++p;
  if (p >= end || out[p] != '#') return;
  replace_coding_cookie_marker(out, p + 1, end);
}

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
    neutralize_coding_cookie_line(out, pos, end);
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
                                      baseline, args.compat_complexipy);
    case OutputFormat::Sarif:
      return report::serialize_sarif(rows, args.max_complexity_allowed,
                                     baseline, args.compat_complexipy);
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
                                    resolved, error, args.compat_complexipy))
    return false;
  std::filesystem::path dir =
    std::filesystem::path(resolved[0].path).parent_path();
  if (dir.empty()) dir = ".";
  saved_path =
    (dir / compatibility::ignored_json(args.compat_complexipy)).string();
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

void append_ignored_rows(const std::string& path, const FileAnalysis& analysis,
                         std::vector<IgnoredRow>& ignored_rows,
                         std::vector<RemovableRow>& removable_rows) {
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

enum class FileAnalyzeOutcome : std::uint8_t { Skip, Failed, Added };

struct FileAnalyzeResult {
  FileAnalyzeOutcome outcome{FileAnalyzeOutcome::Skip};
  std::vector<std::string> errors;
  std::optional<FileState> state;
  std::vector<IgnoredRow> ignored_rows;
  std::vector<RemovableRow> removable_rows;
};

FileAnalyzeResult analyze_one_file(
  std::string path, const std::string& original_path, TSParser* parser,
  const CLI_ARGUMENTS& cli_args, bool collect_ignores, bool attach_plans,
  const RuleSet& rule_set, unsigned int max_allowed) {
  FileAnalyzeResult result;
  Language lang = language_from_path(path);
  const LanguageInfo* info = language_info(lang);
  if (info == nullptr) return result;
  if (!ts_parser_set_language(parser, info->grammar(path))) {
    result.errors.push_back("Failed to process " + path +
                            ": cannot load the language grammar");
    result.outcome = FileAnalyzeOutcome::Failed;
    return result;
  }
  std::string source_code;
  try {
    source_code = load_file_content(path);
  } catch (const std::runtime_error& e) {
    result.errors.emplace_back(e.what());
    result.outcome = FileAnalyzeOutcome::Failed;
    return result;
  }
  SourceDecoding decoding;
  try {
    decoding = decode_source_pair(source_code, lang);
  } catch (const std::runtime_error& e) {
    result.errors.push_back("Failed to process " + path + ": " + e.what());
    result.outcome = FileAnalyzeOutcome::Failed;
    return result;
  }
  const std::string& decoded = decoding.normalized;
  FileAnalysis analysis;
  try {
    analysis = analyze_file_complexity(
      analysis_source_for(decoded, lang), parser, lang, cli_args.check_script,
      cli_args.no_ignore, collect_ignores, max_allowed);
  } catch (const std::runtime_error& e) {
    result.errors.push_back("Failed to process " + path + ": " + e.what());
    result.outcome = FileAnalyzeOutcome::Failed;
    return result;
  }
  if (collect_ignores)
    append_ignored_rows(path, analysis, result.ignored_rows,
                        result.removable_rows);
  if (attach_plans)
    attach_plans_to_functions(lang, path, decoded, analysis.functions,
                              rule_set);
  result.state = FileState{.path = std::move(path),
                           .original_path = original_path,
                           .lang = lang,
                           .raw = std::move(source_code),
                           .unnormalized = std::move(decoding.decoded),
                           .decoded = std::move(decoding.normalized),
                           .analysis = std::move(analysis)};
  result.outcome = FileAnalyzeOutcome::Added;
  return result;
}

struct AnalyzeBatch {
  std::vector<std::string>& files;
  const std::vector<std::string>& original_files;
  const CLI_ARGUMENTS& cli_args;
  bool collect_ignores;
  bool attach_plans;
  const RuleSet& rule_set;
  unsigned int max_allowed;
  std::vector<FileAnalyzeResult>& results;

  void run(size_t index, TSParser* parser) const {
    results[index] =
      analyze_one_file(files[index], original_files[index], parser, cli_args,
                       collect_ignores, attach_plans, rule_set, max_allowed);
  }
};

void run_analysis_workers(const AnalyzeBatch& batch, TSParser* parser,
                          const std::vector<TSParser*>& extra_parsers) {
  const size_t count = batch.results.size();
  if (extra_parsers.empty()) {
    for (size_t i = 0; i < count; ++i) batch.run(i, parser);
    return;
  }
  std::atomic<size_t> next{0};
  std::exception_ptr failure;
  std::mutex failure_mutex;
  const auto worker = [&](TSParser* thread_parser) {
    try {
      for (size_t index = next.fetch_add(1, std::memory_order_relaxed);
           index < count; index = next.fetch_add(1, std::memory_order_relaxed))
        batch.run(index, thread_parser);
    } catch (...) {
      const std::scoped_lock lock(failure_mutex);
      if (!failure) failure = std::current_exception();
    }
  };
  std::vector<std::thread> threads;
  threads.reserve(extra_parsers.size());
  for (TSParser* extra : extra_parsers) {
    try {
      threads.emplace_back(worker, extra);
    } catch (const std::system_error&) {
      break;
    }
  }
  worker(parser);
  for (auto& thread : threads) thread.join();
  if (failure) std::rethrow_exception(failure);
}

void merge_file_result(FileAnalyzeResult& result, bool& had_failure,
                       std::vector<FileState>& file_states,
                       std::vector<IgnoredRow>& ignored_rows,
                       std::vector<RemovableRow>& removable_rows) {
  for (const auto& error : result.errors) cli_helpers::print_error(error);
  if (result.outcome == FileAnalyzeOutcome::Failed) had_failure = true;
  if (result.state.has_value()) file_states.push_back(std::move(*result.state));
  for (auto& row : result.ignored_rows) ignored_rows.push_back(std::move(row));
  for (auto& row : result.removable_rows)
    removable_rows.push_back(std::move(row));
}

bool analyze_source_files(std::vector<std::string>& files,
                          const std::vector<std::string>& original_files,
                          TSParser* parser, const CLI_ARGUMENTS& cli_args,
                          bool collect_ignores, bool attach_plans,
                          const RuleSet& rule_set, unsigned int max_allowed,
                          bool& had_failure,
                          std::vector<FileState>& file_states,
                          std::vector<IgnoredRow>& ignored_rows,
                          std::vector<RemovableRow>& removable_rows) {
  const size_t count = files.size();
  if (count == 0) return true;
  std::vector<FileAnalyzeResult> results(count);
  const AnalyzeBatch batch{.files = files,
                           .original_files = original_files,
                           .cli_args = cli_args,
                           .collect_ignores = collect_ignores,
                           .attach_plans = attach_plans,
                           .rule_set = rule_set,
                           .max_allowed = max_allowed,
                           .results = results};
  const unsigned int hardware = std::thread::hardware_concurrency();
  const size_t wanted = hardware == 0 ? 1 : std::min<size_t>(hardware, count);
  std::vector<TSParser*> extra_parsers;
  for (size_t i = 1; i < wanted; ++i) {
    TSParser* extra = ts_parser_new();
    if (extra == nullptr) break;
    extra_parsers.push_back(extra);
  }
  struct ExtraParserCleanup {
    std::vector<TSParser*>& parsers;
    ~ExtraParserCleanup() {
      for (TSParser* extra : parsers) ts_parser_delete(extra);
    }
  };
  const ExtraParserCleanup cleanup{extra_parsers};
  try {
    run_analysis_workers(batch, parser, extra_parsers);
  } catch (const std::exception& error) {
    cli_helpers::print_error(std::string("Analysis failed: ") + error.what());
    had_failure = true;
    return false;
  } catch (...) {
    cli_helpers::print_error("Analysis failed with an unknown error");
    had_failure = true;
    return false;
  }
  for (auto& result : results)
    merge_file_result(result, had_failure, file_states, ignored_rows,
                      removable_rows);
  return true;
}

struct OutputMode {
  std::vector<OutputFormat> effective_formats;
  bool has_new_formats{false};
  bool to_stdout{false};
  bool suppress_console{false};
  bool collect_ignores{false};
};

bool resolve_output_mode(const CLI_ARGUMENTS& args, OutputMode& mode) {
  mode.has_new_formats = !args.output_formats.empty();
  if (mode.has_new_formats && args.output == "-" &&
      args.output_formats.size() != 1) {
    cli_helpers::print_error(
      "--output - writes one report to stdout, so select exactly one "
      "--output-format.");
    return false;
  }
  const bool legacy_json = !mode.has_new_formats && args.output_json;
  const bool legacy_csv =
    !mode.has_new_formats && !args.output_json && args.output_csv;
  mode.effective_formats = args.output_formats;
  if (legacy_json)
    mode.effective_formats = {OutputFormat::Json};
  else if (legacy_csv)
    mode.effective_formats = {OutputFormat::Csv};
  const bool legacy_stdout = legacy_json || legacy_csv;
  mode.to_stdout = (mode.has_new_formats && args.output == "-" &&
                    args.output_formats.size() == 1) ||
                   legacy_stdout;
  mode.suppress_console = args.quiet || mode.to_stdout;
  mode.collect_ignores = args.report_ignored || !mode.suppress_console;
  return true;
}

RuleSet resolve_rule_set(const CLI_ARGUMENTS& cli_args,
                         const RuleRegistry& registry,
                         const std::vector<RuleMetadata>& known_rules) {
  auto [rule_set, unknown_rules] =
    RuleSet::resolve(cli_args.select, cli_args.ignore, known_rules);
  for (const auto& unknown : unknown_rules)
    std::cerr << "Warning: "
              << report::escape_controls(unknown_rule_warning(unknown)) << '\n';
  if (!rule_set.has_active_rule(registry.registered_rule_ids()))
    std::cerr << "Warning: "
              << report::escape_controls(std::string(no_active_rule_warning()))
              << '\n';
  return rule_set;
}

bool collect_sourcing(const CLI_ARGUMENTS& cli_args,
                      SourcingReport& sourcing_report,
                      std::vector<std::string>& files,
                      std::vector<std::string>& effective_paths,
                      bool& had_failure) {
  collect_source_files(cli_args.paths, cli_args.languages, cli_args.excludes,
                       files, cli_args.force_exclude, &sourcing_report,
                       cli_args.report_ignored);
  effective_paths = cli_args.paths;
  if (cli_args.force_exclude)
    effective_paths =
      without_excluded_explicit_files(cli_args.paths, cli_args.excludes, ".");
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
  if (!files.empty() || excluded_empty || only_ignored_files) return true;
  if (sourcing_report.missing_inputs.empty())
    cli_helpers::print_error("No matching source files found");
  return false;
}

void append_fix_summary_if_present(std::vector<std::string>& parts,
                                   const FixTarget& target,
                                   const FixReport& report, bool fix_color) {
  const std::string summary =
    format_fix_summary(target.display, report, fix_color, target.line_map);
  if (!summary.empty()) parts.push_back(summary);
}

void filter_fix_skips(FixTarget& target, FixReport& report) {
  std::vector<SkippedFix> filtered_skips;
  for (const auto& skipped : report.skipped) {
    const auto span =
      target.line_map.original_span(skipped.line_start, skipped.line_end);
    const auto key = std::make_tuple(skipped.rule_id, span.first, span.second);
    if (target.reported_skips.insert(key).second)
      filtered_skips.push_back(skipped);
  }
  report.skipped = std::move(filtered_skips);
}

struct FixContext {
  TSParser* parser;
  const CLI_ARGUMENTS& cli_args;
  bool collect_ignores;
  unsigned int max_allowed;
  const RuleSet& rule_set;
  bool& had_failure;
  std::vector<FileState>& file_states;
  std::vector<IgnoredRow>& ignored_rows;
  std::vector<RemovableRow>& removable_rows;
  std::string& fix_console;
  bool dry_run;
  bool fix_color;
  std::string invocation_root;
  std::vector<FixTarget> targets;
  std::vector<std::string> parts;
  bool applied_any{false};
};

void collect_fix_targets(FixContext& ctx) {
  for (size_t i = 0; i < ctx.file_states.size(); ++i) {
    auto& state = ctx.file_states[i];
    auto plans =
      plans_above_threshold(state.analysis.functions, ctx.max_allowed);
    if (plans.empty()) continue;
    std::string raw_text;
    std::string read_error;
    if (!read_fix_target_file(state.original_path, ctx.invocation_root,
                              raw_text, read_error)) {
      cli_helpers::print_error("Failed to read " + state.path + ": " +
                               read_error);
      ctx.had_failure = true;
      continue;
    }
    if (raw_text != state.raw) {
      cli_helpers::print_error(
        "Failed to read " + state.path +
        ": the file changed on disk since cognity read it");
      ctx.had_failure = true;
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
    ctx.targets.push_back(std::move(target));
  }
}

bool apply_fix_pass_target(FixContext& ctx, FixTarget& target,
                           unsigned int pass) {
  if (target.plans.empty()) return false;
  SourceValidator validator = [&](const std::string& patched) {
    try {
      return source_parses(decode_source(patched, target.lang), target.lang);
    } catch (const std::runtime_error&) {
      return false;
    }
  };
  FixReport report = apply_fixes_to_raw_source(target.text, target.unnormalized,
                                               target.normalized, target.lang,
                                               target.plans, validator);
  filter_fix_skips(target, report);
  if (report.applied.empty()) {
    if (!ctx.dry_run)
      append_fix_summary_if_present(ctx.parts, target, report, ctx.fix_color);
    target.plans.clear();
    return false;
  }
  if (!ctx.dry_run) {
    std::string write_error;
    if (!write_fix_target_file(target.path, ctx.invocation_root, target.text,
                               report.patched, write_error)) {
      cli_helpers::print_error("Failed to write " + target.display + ": " +
                               write_error);
      ctx.had_failure = true;
      target.plans.clear();
      return false;
    }
    target.wrote = true;
  }
  ctx.applied_any = true;
  target.changed = true;
  if (pass > 0) ctx.parts.push_back(fix_pass_label(pass + 1, ctx.fix_color));
  ctx.parts.push_back(
    format_fix_diff(target.display, target.text, report, ctx.fix_color));
  if (!ctx.dry_run)
    append_fix_summary_if_present(ctx.parts, target, report, ctx.fix_color);
  register_report_line_map(target.line_map, report);
  target.text = report.patched;
  return true;
}

void refresh_fix_target(FixContext& ctx, FixTarget& target) {
  if (!target.changed) return;
  try {
    if (!ts_parser_set_language(
          ctx.parser, language_info(target.lang)->grammar(target.display)))
      throw std::runtime_error("cannot load the language grammar");
    SourceDecoding decoding = decode_source_pair(target.text, target.lang);
    const std::string& decoded_text = decoding.normalized;
    FileAnalysis fresh = analyze_file_complexity(
      analysis_source_for(decoded_text, target.lang), ctx.parser, target.lang,
      ctx.cli_args.check_script, ctx.cli_args.no_ignore, false,
      ctx.max_allowed);
    attach_plans_to_functions(target.lang, target.display, decoded_text,
                              fresh.functions, ctx.rule_set);
    target.plans = plans_above_threshold(fresh.functions, ctx.max_allowed);
    target.unnormalized = std::move(decoding.decoded);
    target.normalized = decoding.normalized;
  } catch (const std::runtime_error&) {
    target.plans.clear();
  }
  target.changed = false;
}

void run_fix_passes(FixContext& ctx) {
  for (unsigned int pass = 0; pass < 8; ++pass) {
    bool changed = false;
    for (auto& target : ctx.targets) {
      if (apply_fix_pass_target(ctx, target, pass)) changed = true;
    }
    if (!changed) break;
    for (auto& target : ctx.targets) refresh_fix_target(ctx, target);
  }
}

void join_fix_parts(FixContext& ctx) {
  if (!ctx.applied_any) ctx.parts.emplace_back(no_fixes_output());
  for (size_t i = 0; i < ctx.parts.size(); ++i) {
    if (i > 0) ctx.fix_console.push_back('\n');
    ctx.fix_console += ctx.parts[i];
  }
}

void erase_ignored_rows_for_path(std::vector<IgnoredRow>& rows,
                                 const std::string& path) {
  auto tail = std::ranges::remove_if(
    rows, [&](const IgnoredRow& row) { return row.path == path; });
  rows.erase(tail.begin(), tail.end());
}

void erase_removable_rows_for_path(std::vector<RemovableRow>& rows,
                                   const std::string& path) {
  auto tail = std::ranges::remove_if(
    rows, [&](const RemovableRow& row) { return row.path == path; });
  rows.erase(tail.begin(), tail.end());
}

void replace_path_ignores(FixContext& ctx, const FileState& state,
                          const FileAnalysis& fresh) {
  erase_ignored_rows_for_path(ctx.ignored_rows, state.path);
  erase_removable_rows_for_path(ctx.removable_rows, state.path);
  append_ignored_rows(state.path, fresh, ctx.ignored_rows, ctx.removable_rows);
}

void update_written_state(FixContext& ctx, FixTarget& target) {
  auto& state = ctx.file_states[target.state_index];
  state.raw = target.text;
  try {
    SourceDecoding decoding = decode_source_pair(state.raw, state.lang);
    state.unnormalized = std::move(decoding.decoded);
    state.decoded = std::move(decoding.normalized);
    if (!ts_parser_set_language(ctx.parser,
                                language_info(state.lang)->grammar(state.path)))
      throw std::runtime_error("cannot load the language grammar");
    FileAnalysis fresh = analyze_file_complexity(
      analysis_source_for(state.decoded, state.lang), ctx.parser, state.lang,
      ctx.cli_args.check_script, ctx.cli_args.no_ignore, ctx.collect_ignores,
      ctx.max_allowed);
    if (ctx.cli_args.suggest_refactors)
      attach_plans_to_functions(state.lang, state.path, state.decoded,
                                fresh.functions, ctx.rule_set);
    if (ctx.collect_ignores) replace_path_ignores(ctx, state, fresh);
    state.analysis = std::move(fresh);
  } catch (const std::runtime_error& e) {
    cli_helpers::print_error("Failed to process " + state.path + ": " +
                             e.what());
    ctx.had_failure = true;
  }
}

void update_written_files(FixContext& ctx) {
  if (ctx.dry_run) return;
  for (auto& target : ctx.targets) {
    if (!target.wrote) continue;
    update_written_state(ctx, target);
  }
}

void run_fix_phase(TSParser* parser, const CLI_ARGUMENTS& cli_args,
                   bool collect_ignores, unsigned int max_allowed,
                   const RuleSet& rule_set, const RuleRegistry& rule_registry,
                   bool& had_failure, std::vector<FileState>& file_states,
                   std::vector<IgnoredRow>& ignored_rows,
                   std::vector<RemovableRow>& removable_rows,
                   std::string& fix_console) {
  const bool do_fix = cli_args.fix || cli_args.dry_run;
  const bool has_rule_provider = std::ranges::any_of(
    file_states,
    [&](const FileState& state) { return rule_registry.supports(state.lang); });
  if (!do_fix || !has_rule_provider) return;
  const bool fix_color =
    cli_args.color == ColorMode::Yes && !cli_args.plain && !cli_args.quiet;
  std::error_code root_ec;
  const std::string invocation_root =
    std::filesystem::current_path(root_ec).string();
  FixContext ctx{.parser = parser,
                 .cli_args = cli_args,
                 .collect_ignores = collect_ignores,
                 .max_allowed = max_allowed,
                 .rule_set = rule_set,
                 .had_failure = had_failure,
                 .file_states = file_states,
                 .ignored_rows = ignored_rows,
                 .removable_rows = removable_rows,
                 .fix_console = fix_console,
                 .dry_run = cli_args.dry_run,
                 .fix_color = fix_color,
                 .invocation_root = invocation_root};
  collect_fix_targets(ctx);
  run_fix_passes(ctx);
  join_fix_parts(ctx);
  update_written_files(ctx);
}

void build_file_rows(FileState& state, std::vector<report::Row>& all_rows,
                     std::vector<FileComplexity>& file_entries) {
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

void build_report_rows(std::vector<FileState>& file_states,
                       std::vector<report::Row>& all_rows,
                       std::vector<FileComplexity>& file_entries) {
  for (auto& state : file_states)
    build_file_rows(state, all_rows, file_entries);
}

bool ignored_row_less(const IgnoredRow& a, const IgnoredRow& b) {
  if (a.path != b.path) return a.path < b.path;
  return a.line < b.line;
}

bool removable_row_less(const RemovableRow& a, const RemovableRow& b) {
  if (a.path != b.path) return a.path < b.path;
  return a.line < b.line;
}

struct DiffPhase {
  DiffResult result;
  std::string diff_ref;
  std::string diff_only_ref;
  bool enforce_diff{false};
  bool has_diff{false};
};

void prepare_diff(const CLI_PARSE_RESULT& parsed, const CLI_ARGUMENTS& cli_args,
                  const std::vector<std::string>& effective_paths,
                  const std::vector<FileComplexity>& file_entries,
                  unsigned int max_allowed, DiffPhase& phase) {
  phase.diff_ref = cli_args.diff;
  phase.diff_only_ref = cli_args.diff_only;
  const bool both_diff_flags =
    (!phase.diff_ref.empty() && !phase.diff_only_ref.empty()) ||
    (parsed.has_diff && parsed.has_diff_only);
  if (both_diff_flags) {
    std::cerr << "Warning: --diff and --diff-only both set. Using --diff-only "
                 "(visual only, no enforcement).\n";
  }
  if (cli_args.staged && phase.diff_ref.empty() && phase.diff_only_ref.empty())
    phase.diff_ref = "HEAD";
  if ((parsed.has_diff_only || !phase.diff_only_ref.empty()) &&
      (parsed.has_diff || !phase.diff_ref.empty()))
    phase.diff_ref.clear();
  phase.enforce_diff = !phase.diff_ref.empty();
  phase.has_diff = !phase.diff_ref.empty() || !phase.diff_only_ref.empty();
  if (!phase.has_diff) return;
  DiffOptions options;
  options.invocation_path = ".";
  options.git_ref =
    !phase.diff_ref.empty() ? phase.diff_ref : phase.diff_only_ref;
  options.staged = cli_args.staged;
  options.enforce = phase.enforce_diff;
  options.max_complexity_allowed = max_allowed;
  options.no_ignore = cli_args.no_ignore;
  options.paths = effective_paths;
  options.excludes = cli_args.excludes;
  options.languages = cli_args.languages;
  phase.result = compute_run_diff(file_entries, options);
  for (const auto& warning : phase.result.warnings)
    std::cerr << "Warning: " << report::escape_controls(warning) << '\n';
  if (phase.result.staged_unavailable) {
    std::cerr
      << "Warning: --staged requires a git repository; skipping the staged "
         "diff, so the threshold does not decide the exit code.\n";
  }
}

std::map<std::tuple<std::string, std::string, unsigned int>, std::string>
build_row_keys(const std::vector<FileComplexity>& file_entries) {
  std::map<std::tuple<std::string, std::string, unsigned int>, std::string>
    row_keys;
  for (const auto& file : file_entries) {
    const auto keys = identity::function_keys(file.functions);
    for (std::size_t i = 0; i < file.functions.size(); ++i) {
      row_keys[{file.path, file.functions[i].name, file.functions[i].row}] =
        keys[i];
    }
  }
  return row_keys;
}

std::optional<std::set<std::pair<std::string, std::string>>>
build_diff_failures(const DiffResult& diff_result) {
  std::optional<std::set<std::pair<std::string, std::string>>> diff_failures;
  if (!diff_result.has_verdicts ||
      diff_result.verdicts.size() != diff_result.report.entries.size())
    return diff_failures;
  std::set<std::pair<std::string, std::string>> failures;
  for (std::size_t i = 0; i < diff_result.verdicts.size(); ++i) {
    if (diff_result.verdicts[i].kind == VerdictKind::Fails) {
      failures.insert({diff_result.report.entries[i].file_path,
                       diff_result.report.entries[i].func_name});
    }
  }
  diff_failures = std::move(failures);
  return diff_failures;
}

std::optional<SnapshotMap> active_snapshot_for(const SnapshotEvaluation& snap) {
  if (snap.should_run && snap.active_map.has_value()) return snap.active_map;
  return std::nullopt;
}

std::optional<PreviousFunctions> load_previous_functions(
  const CLI_ARGUMENTS& cli_args,
  const std::vector<std::string>& effective_paths,
  const std::vector<FileComplexity>& file_entries) {
  if (cli_args.dry_run || file_entries.empty()) return std::nullopt;
  std::optional<std::string> cache_dir;
  if (!cli_args.cache_dir.empty()) cache_dir = cli_args.cache_dir;
  return remember_previous_functions(".", effective_paths, file_entries,
                                     cache_dir, cli_args.compat_complexipy);
}

bool snapshot_allows(const SnapshotMap& snapshot, const std::string& file,
                     const std::string& file_name, const std::string& key,
                     unsigned int complexity) {
  const auto it = snapshot.find(SnapshotKey{file, file_name, key});
  return it != snapshot.end() && complexity <= it->second;
}

bool compute_row_passing(
  const report::Row& row,
  const std::optional<std::set<std::pair<std::string, std::string>>>&
    diff_failures,
  const std::optional<SnapshotMap>& active_snapshot, bool over,
  const std::string& key, const std::string& file_name) {
  if (diff_failures.has_value()) {
    if (diff_failures->contains({row.file, key})) return false;
    if (!active_snapshot.has_value() || !over) return true;
    return snapshot_allows(*active_snapshot, row.file, file_name, key,
                           row.fn.complexity);
  }
  if (!over) return true;
  if (active_snapshot.has_value())
    return snapshot_allows(*active_snapshot, row.file, file_name, key,
                           row.fn.complexity);
  return false;
}

std::string delta_note_for(const report::Row& row, const std::string& file_name,
                           const PreviousFunctions& previous,
                           bool use_unicode) {
  const auto it = previous.find({row.file, file_name, row.fn.name});
  if (it == previous.end()) {
    return " (new, " + report::delta_glyph(use_unicode) + " = +" +
           std::to_string(row.fn.complexity) + ")";
  }
  if (it->second != row.fn.complexity) {
    const long long delta = static_cast<long long>(row.fn.complexity) -
                            static_cast<long long>(it->second);
    return " (last: " + std::to_string(it->second) + ", " +
           report::delta_glyph(use_unicode) + " = " + signed_delta(delta) + ")";
  }
  return "";
}

bool update_rows_for_display(
  std::vector<report::Row>& all_rows, const CLI_ARGUMENTS& cli_args,
  const std::map<std::tuple<std::string, std::string, unsigned int>,
                 std::string>& row_keys,
  const std::optional<std::set<std::pair<std::string, std::string>>>&
    diff_failures,
  const std::optional<SnapshotMap>& active_snapshot,
  const std::optional<PreviousFunctions>& previous_functions) {
  bool display_ok = true;
  std::optional<bool> console_unicode;
  for (auto& row : all_rows) {
    const auto key_it = row_keys.find({row.file, row.fn.name, row.fn.row});
    const std::string key =
      key_it == row_keys.end() ? row.fn.name : key_it->second;
    row.identity_key = key;
    const std::string file_name = report::file_name_for(row.file);
    const bool over =
      std::cmp_greater(row.fn.complexity, cli_args.max_complexity_allowed);
    const bool passes = compute_row_passing(row, diff_failures, active_snapshot,
                                            over, key, file_name);
    row.passing = passes;
    if (!passes) display_ok = false;
    if (previous_functions.has_value() && over) {
      if (!console_unicode.has_value())
        console_unicode = report::console_uses_unicode();
      row.delta_note =
        delta_note_for(row, file_name, *previous_functions, *console_unicode);
    }
  }
  return display_ok;
}

void add_verdict_baseline(const DiffResult& diff_result,
                          report::DiffBaseline& baseline) {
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
}

void add_report_baseline(const DiffResult& diff_result,
                         report::DiffBaseline& baseline) {
  for (const auto& entry : diff_result.report.entries) {
    if (!entry.new_complexity.has_value()) continue;
    baseline.complexities[{entry.file_path, entry.func_name}] =
      entry.old_complexity;
  }
}

void build_diff_baseline(const DiffResult& diff_result, const DiffPhase& phase,
                         const std::vector<report::Row>& all_rows,
                         std::optional<report::DiffBaseline>& diff_baseline) {
  if (!(diff_result.report_available && phase.has_diff)) return;
  report::DiffBaseline baseline;
  if (diff_result.has_verdicts &&
      diff_result.verdicts.size() == diff_result.report.entries.size()) {
    add_verdict_baseline(diff_result, baseline);
  } else {
    add_report_baseline(diff_result, baseline);
  }
  if (phase.enforce_diff) {
    std::set<std::pair<std::string, std::string>> failing;
    for (const auto& row : all_rows) {
      if (row.passing.has_value() && !*row.passing)
        failing.insert({row.file, row.identity_key});
    }
    baseline.failing = std::move(failing);
  }
  diff_baseline = std::move(baseline);
}

int compute_exit_code(bool enforce_diff, bool diff_ok, bool snapshot_ok,
                      bool paths_ok, bool display_ok, bool ignore_complexity) {
  if (enforce_diff) {
    return (diff_ok && paths_ok && snapshot_ok) ? 0 : 1;
  }
  return ((display_ok || ignore_complexity) && snapshot_ok && paths_ok) ? 0 : 1;
}

void print_report_table(const std::vector<report::Row>& all_rows,
                        const CLI_ARGUMENTS& cli_args, bool show_plans) {
  report::print_table(all_rows, cli_args.sort, cli_args.max_function_width,
                      cli_args.max_complexity_allowed,
                      cli_args.ignore_complexity, cli_args.quiet,
                      cli_args.detail, cli_args.failed, cli_args.plain,
                      cli_args.top, cli_args.color, show_plans);
}

bool write_new_format_outputs(const std::vector<report::Row>& all_rows,
                              const CLI_ARGUMENTS& cli_args,
                              const OutputMode& output_mode,
                              const report::DiffBaseline* baseline_ptr,
                              bool show_plans) {
  std::vector<report::ResolvedOutput> resolved;
  std::string error;
  if (!report::resolve_output_paths(output_mode.effective_formats,
                                    cli_args.output, ".", resolved, error,
                                    cli_args.compat_complexipy)) {
    cli_helpers::print_error(error);
    return false;
  }
  for (const auto& output : resolved) {
    const std::string content = render_format(output.format, all_rows, cli_args,
                                              baseline_ptr, show_plans);
    if (!write_text_file(output.path, content)) {
      cli_helpers::print_error("Failed to write report to " + output.path);
      return false;
    }
    std::cout << "Results saved at " << report::escape_controls(output.path)
              << '\n';
  }
  return true;
}

bool handle_output_channels(const std::vector<report::Row>& all_rows,
                            const CLI_ARGUMENTS& cli_args,
                            const OutputMode& output_mode,
                            const report::DiffBaseline* baseline_ptr,
                            bool show_plans) {
  if (output_mode.to_stdout) {
    const std::string content =
      render_format(output_mode.effective_formats[0], all_rows, cli_args,
                    baseline_ptr, show_plans);
    std::cout << content;
  } else if (output_mode.has_new_formats) {
    if (!write_new_format_outputs(all_rows, cli_args, output_mode, baseline_ptr,
                                  show_plans))
      return false;
    if (!output_mode.suppress_console)
      print_report_table(all_rows, cli_args, show_plans);
  } else if (!output_mode.suppress_console) {
    print_report_table(all_rows, cli_args, show_plans);
  }
  return true;
}

void emit_fix_console(const std::string& fix_console, bool suppress_console) {
  if (!suppress_console && !fix_console.empty())
    std::cout << fix_console << '\n';
}

bool emit_ignored_report(const std::vector<IgnoredRow>& ignored_rows,
                         const CLI_ARGUMENTS& cli_args,
                         const OutputMode& output_mode,
                         const SourcingReport& sourcing_report) {
  if (!cli_args.report_ignored) return true;
  print_ignored_report(ignored_rows, sourcing_report, cli_args.no_ignore,
                       !output_mode.suppress_console);
  if (!has_format(output_mode.effective_formats, OutputFormat::Json))
    return true;
  std::string saved_path;
  std::string error;
  if (!write_ignored_json(ignored_rows, cli_args, ".", saved_path, error)) {
    cli_helpers::print_error(error);
    return false;
  }
  if (saved_path.empty()) return true;
  const std::string message = "Ignored locations saved at " + saved_path;
  if (output_mode.to_stdout)
    std::cerr << report::escape_controls(message) << '\n';
  else
    std::cout << report::escape_controls(message) << '\n';
  return true;
}

void emit_removable_rows(const std::vector<RemovableRow>& removable_rows,
                         bool suppress_console) {
  if (suppress_console || removable_rows.empty()) return;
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

void emit_snapshot_messages(const SnapshotEvaluation& snap,
                            const std::string& snapshot_path,
                            bool suppress_console) {
  if (suppress_console || !snap.should_run) return;
  if (snap.messages.empty()) {
    std::cout << "Snapshot watermark passed. Baseline stored at "
              << report::escape_controls(snapshot_path) << '\n';
    return;
  }
  for (const auto& message : snap.messages) {
    std::cout << "Snapshot watermark: " << report::escape_controls(message)
              << '\n';
  }
}

void emit_diff_report(const DiffResult& diff_result, bool suppress_console) {
  if (suppress_console || !diff_result.report_available) return;
  std::cout << render_diff(diff_result) << '\n';
}

std::optional<int> parse_cli_arguments(std::vector<std::string>& args,
                                       CLI_PARSE_RESULT& parsed) {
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
    if (code.has_value()) return code;
  }
  return std::nullopt;
}

std::optional<int> resolve_config_session(CLI_PARSE_RESULT& parsed,
                                          CLI_ARGUMENTS& cli_args) {
  ConfigLoadOptions load_options;
  load_options.isolated = parsed.has_isolated && parsed.args.isolated;
  load_options.compat_complexipy = parsed.args.compat_complexipy;
  if (parsed.has_config) load_options.config_path = parsed.args.config_path;
  ConfigResolutionResult resolution = resolve_config(".", load_options, parsed);
  for (const auto& warning : resolution.warnings)
    std::cerr << "Warning: " << report::escape_controls(warning) << '\n';
  if (!resolution.ok) {
    cli_helpers::print_error(resolution.error);
    return 1;
  }
  cli_args = resolution.args;
  if (!cli_args.explain.empty()) {
    const auto code = run_explain(cli_args.explain);
    if (code.has_value()) return code;
  }
  if (cli_args.paths.empty()) {
    cli_helpers::print_error(
      "expected at least one path (via CLI or cognity.toml)");
    return 1;
  }
  return std::nullopt;
}

std::optional<int> resolve_cli_session(std::vector<std::string>& args,
                                       CLI_PARSE_RESULT& parsed,
                                       CLI_ARGUMENTS& cli_args) {
  const auto early = parse_cli_arguments(args, parsed);
  if (early.has_value()) return early;
  return resolve_config_session(parsed, cli_args);
}

bool emit_reports(const std::vector<report::Row>& all_rows,
                  const CLI_ARGUMENTS& cli_args, const OutputMode& output_mode,
                  const report::DiffBaseline* baseline_ptr, bool show_plans,
                  const std::string& fix_console,
                  const std::vector<IgnoredRow>& ignored_rows,
                  const std::vector<RemovableRow>& removable_rows,
                  const SourcingReport& sourcing_report,
                  const SnapshotEvaluation& snap,
                  const std::string& snapshot_path,
                  const DiffPhase& diff_phase) {
  if (!handle_output_channels(all_rows, cli_args, output_mode, baseline_ptr,
                              show_plans))
    return false;
  emit_fix_console(fix_console, output_mode.suppress_console);
  if (!emit_ignored_report(ignored_rows, cli_args, output_mode,
                           sourcing_report))
    return false;
  emit_removable_rows(removable_rows, output_mode.suppress_console);
  emit_snapshot_messages(snap, snapshot_path, output_mode.suppress_console);
  emit_diff_report(diff_phase.result, output_mode.suppress_console);
  return true;
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  _setmode(_fileno(stdout), _O_BINARY);
#endif
  std::vector<std::string> args = args_to_string(argv, argc);
  if (!args.empty() && args.front() == "lsp") return run_lsp_server();
  CLI_PARSE_RESULT parsed;
  CLI_ARGUMENTS cli_args;
  const auto early_exit = resolve_cli_session(args, parsed, cli_args);
  if (early_exit.has_value()) return *early_exit;

  OutputMode output_mode;
  if (!resolve_output_mode(cli_args, output_mode)) return 1;
  const bool do_fix = cli_args.fix || cli_args.dry_run;
  const auto& rule_registry = default_rule_registry();
  const auto known_rules = rule_registry.registered_rules();
  const RuleSet rule_set =
    resolve_rule_set(cli_args, rule_registry, known_rules);

  SourcingReport sourcing_report;
  std::vector<std::string> files;
  std::vector<std::string> effective_paths;
  bool had_failure = false;
  if (!collect_sourcing(cli_args, sourcing_report, files, effective_paths,
                        had_failure))
    return 1;

  std::vector<std::string> original_files = files;
  for (size_t i = 0; i < files.size(); ++i)
    files[i] = normalize_report_path(original_files[i]);

  TSParser* parser = ts_parser_new();
  std::vector<FileState> file_states;
  std::vector<IgnoredRow> ignored_rows;
  std::vector<RemovableRow> removable_rows;
  const unsigned int max_allowed =
    static_cast<unsigned int>(std::max(0, cli_args.max_complexity_allowed));

  if (!analyze_source_files(
        files, original_files, parser, cli_args, output_mode.collect_ignores,
        cli_args.suggest_refactors || do_fix, rule_set, max_allowed,
        had_failure, file_states, ignored_rows, removable_rows)) {
    ts_parser_delete(parser);
    return 1;
  }

  std::string fix_console;
  run_fix_phase(parser, cli_args, output_mode.collect_ignores, max_allowed,
                rule_set, rule_registry, had_failure, file_states, ignored_rows,
                removable_rows, fix_console);

  std::vector<report::Row> all_rows;
  std::vector<FileComplexity> file_entries;
  build_report_rows(file_states, all_rows, file_entries);
  std::ranges::sort(ignored_rows, ignored_row_less);
  std::ranges::sort(removable_rows, removable_row_less);

  const std::string snapshot_path =
    std::string("./") +
    compatibility::snapshot_file(cli_args.compat_complexipy);
  SnapshotEvaluation snap = evaluate_snapshot(
    cli_args.snapshot_create, cli_args.snapshot_ignore, !cli_args.dry_run,
    snapshot_path, max_allowed, file_entries);
  if (!snap.error.empty()) {
    cli_helpers::print_error(snap.error);
    ts_parser_delete(parser);
    return 1;
  }

  DiffPhase diff_phase;
  prepare_diff(parsed, cli_args, effective_paths, file_entries, max_allowed,
               diff_phase);
  const auto row_keys = build_row_keys(file_entries);
  const auto diff_failures = build_diff_failures(diff_phase.result);
  const auto active_snapshot = active_snapshot_for(snap);
  const auto previous_functions =
    load_previous_functions(cli_args, effective_paths, file_entries);
  const bool display_ok =
    update_rows_for_display(all_rows, cli_args, row_keys, diff_failures,
                            active_snapshot, previous_functions);

  std::optional<report::DiffBaseline> diff_baseline;
  build_diff_baseline(diff_phase.result, diff_phase, all_rows, diff_baseline);
  const report::DiffBaseline* baseline_ptr =
    diff_baseline.has_value() ? &*diff_baseline : nullptr;
  const bool paths_ok = !had_failure;
  const bool snapshot_ok = snap.snapshot_ok;
  const bool diff_ok =
    !diff_phase.result.has_verdicts || diff_phase.result.diff_ok;
  const int exit_code =
    compute_exit_code(diff_phase.enforce_diff, diff_ok, snapshot_ok, paths_ok,
                      display_ok, cli_args.ignore_complexity);
  const bool show_plans = cli_args.suggest_refactors && !cli_args.dry_run;

  if (!emit_reports(all_rows, cli_args, output_mode, baseline_ptr, show_plans,
                    fix_console, ignored_rows, removable_rows, sourcing_report,
                    snap, snapshot_path, diff_phase)) {
    ts_parser_delete(parser);
    return 1;
  }
  ts_parser_delete(parser);
  return exit_code;
}
