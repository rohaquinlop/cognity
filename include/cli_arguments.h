#ifndef CLI_ARGUMENTS_H
#define CLI_ARGUMENTS_H

#include <cstdint>
#include <string>
#include <vector>

#include "./gsg.h"

enum DetailType { LOW, NORMAL };

enum SortType { ASC, DESC, NAME };

enum class ColorMode : std::uint8_t { Auto, Yes, No };

enum class OutputFormat : std::uint8_t { Csv, Json, Gitlab, Sarif };

struct CLI_ARGUMENTS {
  std::vector<std::string> paths;
  // Optional: files or directories to exclude from scanning
  std::vector<std::string> excludes;
  int max_complexity_allowed = 15;  // --max-complexity-allowed -mx
  bool quiet = false;               // --quiet -q
  bool ignore_complexity = false;   // --ignore-complexity -i
  DetailType detail = NORMAL;       // --detail (long-only)
  SortType sort = ASC;              // --sort -s
  bool output_csv = false;          // --output-csv -csv (legacy alias)
  bool output_json = false;         // --output-json -json (legacy alias)
  std::vector<OutputFormat> output_formats;  // --output-format
  std::string output;                        // --output
  bool failed = false;                       // --failed -f
  ColorMode color = ColorMode::Auto;         // --color -C
  int top = 0;                               // --top -t
  bool plain = false;                        // --plain
  // If > 0, truncate function names to this width when printing
  int max_function_width = 0;  // --max-fn-width -fw
  // Show help/usage and exit
  bool show_help = false;  // --help -h
  // Show version and exit
  bool show_version = false;  // --version -V
  // Optional filter: if non-empty, only these languages are considered
  std::vector<Language> languages;
  bool check_script = false;       // --check-script
  bool no_ignore = false;          // --no-ignore
  bool report_ignored = false;     // --report-ignored
  bool force_exclude = false;      // --force-exclude
  std::string config_path;         // --config
  bool isolated = false;           // --isolated
  bool compat_complexipy = false;  // --compat complexipy
  // Refactoring rule options (#52) and reserved option parsing (#53).
  std::vector<std::string> select;
  std::vector<std::string> ignore;
  bool snapshot_create = false;
  bool snapshot_ignore = false;
  std::string diff;
  std::string diff_only;
  bool staged = false;
  std::string cache_dir;
  bool suggest_refactors = false;
  bool fix = false;
  bool dry_run = false;
  std::string explain;
};

std::vector<std::string> args_to_string(char**, int);
CLI_ARGUMENTS load_from_vs_arguments(std::vector<std::string>&);

struct CLI_PARSE_RESULT {
  CLI_ARGUMENTS args;
  bool has_paths = false;
  bool has_excludes = false;
  bool has_max_complexity = false;
  bool has_quiet = false;
  bool has_ignore_complexity = false;
  bool has_detail = false;
  bool has_sort = false;
  bool has_output_csv = false;
  bool has_output_json = false;
  bool has_output_formats = false;
  bool has_output = false;
  bool has_failed = false;
  bool has_color = false;
  bool has_top = false;
  bool has_plain = false;
  bool has_max_fn_width = false;
  bool has_lang = false;
  bool has_help = false;
  bool has_version = false;
  bool has_check_script = false;
  bool has_no_ignore = false;
  bool has_report_ignored = false;
  bool has_force_exclude = false;
  bool has_config = false;
  bool has_isolated = false;
  bool has_compat_complexipy = false;
  bool has_select = false;
  bool has_ignore = false;
  bool has_snapshot_create = false;
  bool has_snapshot_ignore = false;
  bool has_diff = false;
  bool has_diff_only = false;
  bool has_staged = false;
  bool has_cache_dir = false;
  bool has_suggest_refactors = false;
  bool has_fix = false;
  bool has_dry_run = false;
  bool has_explain = false;
};

CLI_PARSE_RESULT parse_arguments_relaxed(std::vector<std::string>&);

#endif
