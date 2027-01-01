#ifndef COGNITY_TEST_HARNESS_H
#define COGNITY_TEST_HARNESS_H

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <tuple>
#include <vector>

#include "../include/analysis_runner.h"
#include "../include/builders/javascript_gsg_builder.h"
#include "../include/builders/python_gsg_builder.h"
#include "../include/cache.h"
#include "../include/cache_store.h"
#include "../include/cli_helpers.h"
#include "../include/cognitive_complexity.h"
#include "../include/config.h"
#include "../include/diff.h"
#include "../include/file_operations.h"
#include "../include/fix_engine.h"
#include "../include/gitignore.h"
#include "../include/ignore_stack_cache.h"
#include "../include/languages.h"
#include "../include/markers.h"
#include "../include/output.h"
#include "../include/path_utils.h"
#include "../include/recursion.h"
#include "../include/rules/python_rules.h"
#include "../include/sourcing.h"
#include "../include/ts_handles.h"

// Must stay outside std::exception so analyze_source_files reaches catch (...);
// make_exception_ptr avoids the clang-tidy exception-baseclass warning.
struct WorkerFailure {};

struct RuleCase {
  std::string path;
  Language lang;
  std::map<std::string, unsigned int> functions;
};

struct ModuleCase {
  std::string path;
  Language lang;
  unsigned int plain_module;
  unsigned int script_module;
  unsigned int plain_total;
  unsigned int script_total;
  std::vector<std::pair<unsigned int, unsigned int>> script_lines;
};

struct CoverageCase {
  std::string_view lang;
  std::vector<std::string_view> node_types;
  std::vector<std::string_view> roots;
  std::vector<std::string_view> extra_types;
  std::vector<std::string_view> extra_prefixes;
  std::vector<std::string_view> mapped;
  std::vector<std::string_view> no_score;
};

struct ConstructCase {
  std::string_view label;
  std::string path;
  Language lang;
  std::string_view function;
  unsigned int complexity;
};

struct ConfigTempDir {
  std::filesystem::path path;

  explicit ConfigTempDir(const std::string& name) {
    static int counter = 0;
    const auto stamp = static_cast<long long>(
      std::chrono::steady_clock::now().time_since_epoch().count());
    path = std::filesystem::temp_directory_path() /
           ("cognity_config_" + name + "_" + std::to_string(stamp) + "_" +
            std::to_string(counter++));
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
    std::filesystem::create_directories(path, ec);
  }

  ~ConfigTempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }

  ConfigTempDir(const ConfigTempDir&) = delete;
  ConfigTempDir& operator=(const ConfigTempDir&) = delete;
};

extern std::string last_worker_error;

std::string read_file(const std::filesystem::path& p);
FileAnalysis analyze_source_full(const std::string& src, Language lang,
                                 std::string_view path = "",
                                 bool check_script = false);
std::vector<FunctionComplexity> analyze_source(const std::string& src,
                                               Language lang,
                                               std::string_view path = "");
std::filesystem::path project_root();
std::vector<FunctionComplexity> analyze_file(const std::filesystem::path& rel,
                                             Language lang);
FileAnalysis analyze_file_full(const std::filesystem::path& rel, Language lang,
                               bool check_script = false);
unsigned int total(const std::vector<FunctionComplexity>& fns);
unsigned int compute_file_complexity_lang(const std::filesystem::path& rel,
                                          Language lang);
std::filesystem::path make_temp_dir(const std::string& name);
void write_temp_file(const std::filesystem::path& path,
                     const std::string& content);
std::vector<std::string> sorted_paths(const std::vector<std::string>& paths);
FileAnalyzeResult throw_worker_error(const std::string&, const std::string&,
                                     TSParser*, const CLI_ARGUMENTS&, bool,
                                     bool, const RuleSet&, unsigned int);
FileAnalyzeResult throw_worker_nonstd(const std::string&, const std::string&,
                                      TSParser*, const CLI_ARGUMENTS&, bool,
                                      bool, const RuleSet&, unsigned int);
void capture_worker_error(const std::string& message);

unsigned int row_cost(const std::vector<FunctionComplexity>& fns,
                      unsigned int row);
unsigned int module_row_cost(const std::vector<FunctionComplexity>& fns,
                             unsigned int row);
std::vector<std::pair<std::string, unsigned int>> recursion_cases();
std::vector<std::tuple<std::string, Language, unsigned int>>
c_recursion_cases();
std::vector<std::pair<std::string, unsigned int>> rust_recursion_cases();
std::vector<RuleCase> rule_cases();
std::vector<ModuleCase> module_cases();
std::vector<CoverageCase> coverage_cases();
std::vector<ConstructCase> construct_cases();
bool check_constructs();
bool check_coverage(const CoverageCase& cc);

void write_config_file(const std::filesystem::path& path,
                       const std::string& text);
void remove_config_file(const std::filesystem::path& path);
bool text_has(const std::string& text, const std::string& needle);
std::string toml_basic_string(const std::string& value);
CLI_PARSE_RESULT cli_with_paths(std::vector<std::string> paths);
bool run_config_tests();

const nlohmann::json* entries_of(const nlohmann::json& root);
bool run_cache_tests();

CLI_PARSE_RESULT parse_test_args(std::vector<std::string> args);
nlohmann::json parse_json_checked(const std::string& text);
bool expect_parse_throws(const std::vector<std::string>& args,
                         const char* label);
bool run_cli_tests();
bool run_fix_file_tests();

bool test_output();
bool test_sourcing();
bool test_path_utils();
bool test_markers();

#endif
