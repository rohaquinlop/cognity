#include "../include/analysis_runner.h"

#include <algorithm>
#include <exception>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "../include/file_operations.h"
#include "../include/languages.h"

namespace {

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

}  // namespace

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

namespace {

struct AnalyzeBatch {
  std::vector<std::string>& files;
  const std::vector<std::string>& original_files;
  const CLI_ARGUMENTS& cli_args;
  bool collect_ignores;
  bool attach_plans;
  const RuleSet& rule_set;
  unsigned int max_allowed;
  AnalyzeFileFn analyze_file;
  std::vector<FileAnalyzeResult>& results;

  void run(std::size_t index, TSParser* parser) const {
    results[index] =
      analyze_file(files[index], original_files[index], parser, cli_args,
                   collect_ignores, attach_plans, rule_set, max_allowed);
  }
};

void merge_file_result(FileAnalyzeResult& result, bool& had_failure,
                       std::vector<FileState>& file_states,
                       std::vector<IgnoredRow>& ignored_rows,
                       std::vector<RemovableRow>& removable_rows,
                       ErrorReporter report_error) {
  if (report_error != nullptr)
    for (const auto& error : result.errors) report_error(error);
  if (result.outcome == FileAnalyzeOutcome::Failed) had_failure = true;
  if (result.state.has_value()) file_states.push_back(std::move(*result.state));
  for (auto& row : result.ignored_rows) ignored_rows.push_back(std::move(row));
  for (auto& row : result.removable_rows)
    removable_rows.push_back(std::move(row));
}

}  // namespace

FileAnalyzeResult analyze_one_file(
  const std::string& path, const std::string& original_path, TSParser* parser,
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
    std::string load_path = path;
    source_code = load_file_content(load_path);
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
  result.state = FileState{.path = path,
                           .original_path = original_path,
                           .lang = lang,
                           .raw = std::move(source_code),
                           .unnormalized = std::move(decoding.decoded),
                           .decoded = std::move(decoding.normalized),
                           .analysis = std::move(analysis)};
  result.outcome = FileAnalyzeOutcome::Added;
  return result;
}

bool analyze_source_files(
  std::vector<std::string>& files,
  const std::vector<std::string>& original_files, TSParser* parser,
  const CLI_ARGUMENTS& cli_args, bool collect_ignores, bool attach_plans,
  const RuleSet& rule_set, unsigned int max_allowed, bool& had_failure,
  std::vector<FileState>& file_states, std::vector<IgnoredRow>& ignored_rows,
  std::vector<RemovableRow>& removable_rows, ErrorReporter report_error,
  AnalyzeFileFn analyze_file) {
  const std::size_t count = files.size();
  if (count == 0) return true;
  std::vector<FileAnalyzeResult> results(count);
  const AnalyzeBatch batch{.files = files,
                           .original_files = original_files,
                           .cli_args = cli_args,
                           .collect_ignores = collect_ignores,
                           .attach_plans = attach_plans,
                           .rule_set = rule_set,
                           .max_allowed = max_allowed,
                           .analyze_file = analyze_file,
                           .results = results};
  const unsigned int hardware = std::thread::hardware_concurrency();
  const std::size_t wanted =
    hardware == 0 ? 1 : std::min<std::size_t>(hardware, count);
  std::vector<TSParser*> extra_parsers;
  for (std::size_t i = 1; i < wanted; ++i) {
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
    run_indexed_workers(count, parser, extra_parsers,
                        [&](std::size_t index, TSParser* thread_parser) {
                          batch.run(index, thread_parser);
                        });
  } catch (const std::exception& error) {
    if (report_error != nullptr)
      report_error(std::string("Analysis failed: ") + error.what());
    had_failure = true;
    return false;
  } catch (...) {
    if (report_error != nullptr)
      report_error("Analysis failed with an unknown error");
    had_failure = true;
    return false;
  }
  for (auto& result : results)
    merge_file_result(result, had_failure, file_states, ignored_rows,
                      removable_rows, report_error);
  return true;
}
