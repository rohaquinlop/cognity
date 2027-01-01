#pragma once

#include <iostream>

#include "./cli_arguments.h"
#include "./compatibility.h"
#include "./config.h"
#include "./output.h"

namespace cli_helpers {

inline void print_usage() {
  std::cout
    << "Usage: cognity <paths...> [options]\n"
       "       cognity lsp\n"
       "\n"
       "Commands:\n"
       "  lsp                            Start the stdio language server\n"
       "\n"
       "Options:\n"
       "  -mx, --max-complexity-allowed <int>\n"
       "                                Max allowed complexity (default 15)\n"
       "  -q,  --quiet[=true|false]     Quiet mode (no output; exit code "
       "only)\n"
       "  -i,  --ignore-complexity[=true|false]\n"
       "                                Ignore max complexity threshold\n"
       "  -f,  --failed[=true|false]    Show only functions over the "
       "threshold\n"
       "  -C,  --color <auto|yes|no>    Color output mode (default auto)\n"
       "       --detail <low|normal>    Detail level (default normal; "
       "long-only)\n"
       "  -s,  --sort <asc|desc|file_name>\n"
       "                                Sort order (default asc)\n"
       "  -e,  --exclude <list>         Comma-separated files/dirs to exclude\n"
       "  -x,                           Old alias for --exclude\n"
       "       --output <path|->        Output path, directory, or - for "
       "stdout\n"
       "       --output-format <csv|json|gitlab|sarif>\n"
       "                                Machine-readable output format(s)\n"
       "  -t,  --top <int>              Show only the top N functions\n"
       "       --plain[=true|false]     Plain console output\n"
       "       --no-ignore[=true|false] Ignore inline ignore comments\n"
       "       --report-ignored[=true|false]\n"
       "                                Report inline ignore markers\n"
       "       --force-exclude[=true|false]\n"
       "                                Apply excludes to explicit file "
       "inputs\n"
       "       --config <path>          Load a specific config file\n"
       "       --isolated[=true|false]  Do not load any config file\n"
       "       --compat <profile>       Enable a compatibility profile "
       "(complexipy)\n"
       "  -csv, --output-csv           Legacy alias: CSV to stdout\n"
       "  -json, --output-json         Legacy alias: JSON to stdout\n"
       "  -l,  --lang <list>            Comma-separated languages filter (e.g. "
       "py,js)\n"
       "  -fw, --max-fn-width <int>     Truncate function names to width when "
       "printing\n"
       "       --check-script[=true|false]\n"
       "                                Include module scope and <module> row\n"
       "       --snapshot-create[=true|false]\n"
       "                                Save violations to "
    << compatibility::kCognitySnapshotFile
    << "\n"
       "       --snapshot-ignore[=true|false]\n"
       "                                Skip snapshot comparison\n"
       "  -d,  --diff <ref>             Compare against a git ref\n"
       "       --diff-only <ref>        Show a git diff without enforcement\n"
       "       --staged[=true|false]    Compare staged changes\n"
       "       --cache-dir <path>       Analysis cache directory\n"
       "       --select <list>          Refactoring rule selection\n"
       "       --ignore <list>          Refactoring rule ignore list\n"
       "       --suggest-refactors[=true|false]\n"
       "                                Show refactor plans\n"
       "       --fix[=true|false]       Apply safe fixes\n"
       "       --dry-run[=true|false]   Show fixes without writing\n"
       "       --explain <RULE>         Explain a refactoring rule\n"
       "  -h,  --help                   Show this help and exit\n"
       "  -V,  --version                Show version and exit\n"
       "\n"
       "Note: place options after paths; directories are scanned recursively.\n"
       "\n"
       "Config files are searched in this order: cognity.toml, "
    << compatibility::kConfigToml << ",\n"
    << compatibility::kDotConfigToml << ", pyproject.toml ["
    << compatibility::kPyprojectSection
    << "].\n"
       "Use --compat complexipy for the compatibility config order.\n"
       "CLI options override the config file. Use --config or --isolated to "
       "pin\n"
       "the config source.\n";
}

inline void print_version() {
  std::cout << "cognity " << COGNITY_VERSION << '\n';
}

inline void print_error(const std::string& message) {
  term::Painter p;
  p.init(false, false);
  p.print(std::cerr, term::Style::red,
          std::string("Error: ") + report::escape_controls(message), true);
  std::cerr << '\n';
}

inline bool ensure_parser_created(TSParser* parser) {
  if (parser != nullptr) return true;
  print_error("Failed to create a tree-sitter parser");
  return false;
}

inline CLI_ARGUMENTS merge_cli_and_config(const LoadedConfig& file_cfg,
                                          const CLI_PARSE_RESULT& parsed) {
  CLI_ARGUMENTS cli_args;  // start with defaults
  if (file_cfg.loaded) {
    if (file_cfg.present.max_complexity)
      cli_args.max_complexity_allowed = file_cfg.args.max_complexity_allowed;
    if (file_cfg.present.quiet) cli_args.quiet = file_cfg.args.quiet;
    if (file_cfg.present.ignore_complexity)
      cli_args.ignore_complexity = file_cfg.args.ignore_complexity;
    if (file_cfg.present.detail) cli_args.detail = file_cfg.args.detail;
    if (file_cfg.present.sort) cli_args.sort = file_cfg.args.sort;
    if (file_cfg.present.output_csv)
      cli_args.output_csv = file_cfg.args.output_csv;
    if (file_cfg.present.output_json)
      cli_args.output_json = file_cfg.args.output_json;
    if (file_cfg.present.output_formats)
      cli_args.output_formats = file_cfg.args.output_formats;
    if (file_cfg.present.failed) cli_args.failed = file_cfg.args.failed;
    if (file_cfg.present.color) cli_args.color = file_cfg.args.color;
    if (file_cfg.present.no_ignore)
      cli_args.no_ignore = file_cfg.args.no_ignore;
    if (file_cfg.present.report_ignored)
      cli_args.report_ignored = file_cfg.args.report_ignored;
    if (file_cfg.present.force_exclude)
      cli_args.force_exclude = file_cfg.args.force_exclude;
    if (file_cfg.output.has_value()) cli_args.output = *file_cfg.output;
    if (file_cfg.present.max_fn_width)
      cli_args.max_function_width = file_cfg.args.max_function_width;
    if (file_cfg.present.languages)
      cli_args.languages = file_cfg.args.languages;
    if (file_cfg.present.paths) cli_args.paths = file_cfg.args.paths;
    if (file_cfg.present.excludes) cli_args.excludes = file_cfg.args.excludes;
    if (file_cfg.present.check_script)
      cli_args.check_script = file_cfg.args.check_script;
    if (file_cfg.present.snapshot_create)
      cli_args.snapshot_create = file_cfg.args.snapshot_create;
    if (file_cfg.present.snapshot_ignore)
      cli_args.snapshot_ignore = file_cfg.args.snapshot_ignore;
    if (file_cfg.cache_dir.has_value())
      cli_args.cache_dir = *file_cfg.cache_dir;
    const bool section_active =
      !(file_cfg.diff_branch.has_value() && file_cfg.diff_branch->empty());
    if (section_active) {
      if (!parsed.has_diff && !parsed.has_diff_only &&
          file_cfg.diff_branch.has_value() && !file_cfg.diff_branch->empty())
        cli_args.diff = *file_cfg.diff_branch;
      if (!parsed.has_staged && file_cfg.diff_staged.has_value())
        cli_args.staged = *file_cfg.diff_staged;
    }
    if (file_cfg.present.select) cli_args.select = file_cfg.args.select;
    if (file_cfg.present.ignore) cli_args.ignore = file_cfg.args.ignore;
    if (file_cfg.present.suggest_refactors)
      cli_args.suggest_refactors = file_cfg.args.suggest_refactors;
    if (file_cfg.present.fix) cli_args.fix = file_cfg.args.fix;
    if (file_cfg.present.dry_run) cli_args.dry_run = file_cfg.args.dry_run;
    if (file_cfg.present.explain) cli_args.explain = file_cfg.args.explain;
  }

  // Apply CLI overrides where present.
  if (parsed.has_max_complexity)
    cli_args.max_complexity_allowed = parsed.args.max_complexity_allowed;
  if (parsed.has_quiet) cli_args.quiet = parsed.args.quiet;
  if (parsed.has_ignore_complexity)
    cli_args.ignore_complexity = parsed.args.ignore_complexity;
  if (parsed.has_detail) cli_args.detail = parsed.args.detail;
  if (parsed.has_sort) cli_args.sort = parsed.args.sort;
  if (parsed.has_output_csv) cli_args.output_csv = parsed.args.output_csv;
  if (parsed.has_output_json) cli_args.output_json = parsed.args.output_json;
  if (parsed.has_output_formats)
    cli_args.output_formats = parsed.args.output_formats;
  if (parsed.has_output) cli_args.output = parsed.args.output;
  if (parsed.has_failed) cli_args.failed = parsed.args.failed;
  if (parsed.has_color) cli_args.color = parsed.args.color;
  if (parsed.has_top) cli_args.top = parsed.args.top;
  if (parsed.has_plain) cli_args.plain = parsed.args.plain;
  if (parsed.has_max_fn_width)
    cli_args.max_function_width = parsed.args.max_function_width;
  if (parsed.has_lang) cli_args.languages = parsed.args.languages;
  if (parsed.has_paths) cli_args.paths = parsed.args.paths;
  if (parsed.has_excludes) cli_args.excludes = parsed.args.excludes;
  if (parsed.has_check_script) cli_args.check_script = parsed.args.check_script;
  if (parsed.has_no_ignore) cli_args.no_ignore = parsed.args.no_ignore;
  if (parsed.has_report_ignored)
    cli_args.report_ignored = parsed.args.report_ignored;
  if (parsed.has_force_exclude)
    cli_args.force_exclude = parsed.args.force_exclude;
  if (parsed.has_config) cli_args.config_path = parsed.args.config_path;
  if (parsed.has_isolated) cli_args.isolated = parsed.args.isolated;
  if (parsed.has_compat_complexipy)
    cli_args.compat_complexipy = parsed.args.compat_complexipy;
  if (parsed.has_select) cli_args.select = parsed.args.select;
  if (parsed.has_ignore) cli_args.ignore = parsed.args.ignore;
  if (parsed.has_snapshot_create)
    cli_args.snapshot_create = parsed.args.snapshot_create;
  if (parsed.has_snapshot_ignore)
    cli_args.snapshot_ignore = parsed.args.snapshot_ignore;
  if (parsed.has_diff) cli_args.diff = parsed.args.diff;
  if (parsed.has_diff_only) cli_args.diff_only = parsed.args.diff_only;
  if (parsed.has_staged) cli_args.staged = parsed.args.staged;
  if (parsed.has_cache_dir) cli_args.cache_dir = parsed.args.cache_dir;
  if (parsed.has_suggest_refactors)
    cli_args.suggest_refactors = parsed.args.suggest_refactors;
  if (parsed.has_fix) cli_args.fix = parsed.args.fix;
  if (parsed.has_dry_run) cli_args.dry_run = parsed.args.dry_run;
  if (parsed.has_explain) cli_args.explain = parsed.args.explain;
  if (cli_args.fix || cli_args.dry_run) cli_args.suggest_refactors = true;

  return cli_args;
}

}  // namespace cli_helpers
