#ifndef ANALYSIS_RUNNER_H
#define ANALYSIS_RUNNER_H

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "./cli_arguments.h"
#include "./cognitive_complexity.h"
#include "./refactor_rules.h"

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

struct FileState {
  std::string path;
  std::string original_path;
  Language lang{Language::Unknown};
  std::string raw;
  std::string unnormalized;
  std::string decoded;
  FileAnalysis analysis;
};

enum class FileAnalyzeOutcome : std::uint8_t { Skip, Failed, Added };

struct FileAnalyzeResult {
  FileAnalyzeOutcome outcome{FileAnalyzeOutcome::Skip};
  std::vector<std::string> errors;
  std::optional<FileState> state;
  std::vector<IgnoredRow> ignored_rows;
  std::vector<RemovableRow> removable_rows;
};

using AnalyzeFileFn = FileAnalyzeResult (*)(const std::string&,
                                            const std::string&, TSParser*,
                                            const CLI_ARGUMENTS&, bool, bool,
                                            const RuleSet&, unsigned int);

using ErrorReporter = void (*)(const std::string&);

std::string analysis_source_for(const std::string& decoded, Language lang);

void append_ignored_rows(const std::string& path, const FileAnalysis& analysis,
                         std::vector<IgnoredRow>& ignored_rows,
                         std::vector<RemovableRow>& removable_rows);

void attach_plans_to_functions(Language lang, const std::string& path,
                               const std::string& source,
                               std::vector<FunctionComplexity>& functions,
                               const RuleSet& rules);

FileAnalyzeResult analyze_one_file(
  const std::string& path, const std::string& original_path, TSParser* parser,
  const CLI_ARGUMENTS& cli_args, bool collect_ignores, bool attach_plans,
  const RuleSet& rule_set, unsigned int max_allowed);

template <typename Parser, typename Run, typename Spawn>
void run_indexed_workers_with(std::size_t count, Parser* parser,
                              const std::vector<Parser*>& extra_parsers,
                              Run&& run, Spawn&& spawn) {
  if (extra_parsers.empty()) {
    for (std::size_t i = 0; i < count; ++i) run(i, parser);
    return;
  }
  std::atomic<std::size_t> next{0};
  std::exception_ptr failure;
  std::mutex failure_mutex;
  const auto worker = [&](Parser* thread_parser) {
    try {
      for (std::size_t index = next.fetch_add(1, std::memory_order_relaxed);
           index < count; index = next.fetch_add(1, std::memory_order_relaxed))
        run(index, thread_parser);
    } catch (...) {
      const std::scoped_lock lock(failure_mutex);
      if (!failure) failure = std::current_exception();
    }
  };
  std::vector<std::thread> threads;
  threads.reserve(extra_parsers.size());
  for (Parser* extra : extra_parsers) {
    try {
      threads.push_back(spawn(worker, extra));
    } catch (const std::system_error&) {
      break;
    }
  }
  worker(parser);
  for (auto& thread : threads) thread.join();
  if (failure) std::rethrow_exception(failure);
}

template <typename Parser, typename Run>
void run_indexed_workers(std::size_t count, Parser* parser,
                         const std::vector<Parser*>& extra_parsers, Run&& run) {
  run_indexed_workers_with(count, parser, extra_parsers, run,
                           [](const auto& worker, Parser* extra) {
                             return std::thread(worker, extra);
                           });
}

bool analyze_source_files(
  std::vector<std::string>& files,
  const std::vector<std::string>& original_files, TSParser* parser,
  const CLI_ARGUMENTS& cli_args, bool collect_ignores, bool attach_plans,
  const RuleSet& rule_set, unsigned int max_allowed, bool& had_failure,
  std::vector<FileState>& file_states, std::vector<IgnoredRow>& ignored_rows,
  std::vector<RemovableRow>& removable_rows, ErrorReporter report_error,
  AnalyzeFileFn analyze_file = analyze_one_file);

#endif
