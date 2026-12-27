#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "../include/cli_arguments.h"
#include "../include/cli_helpers.h"
#include "../include/cognitive_complexity.h"
#include "../include/config.h"
#include "../include/file_operations.h"
#include "../include/languages.h"
#include "../include/output.h"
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

bool write_text_file(const std::string& path, const std::string& content) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out.is_open()) return false;
  out << content;
  return out.good();
}

std::string render_format(OutputFormat format,
                          const std::vector<report::Row>& rows,
                          const CLI_ARGUMENTS& args) {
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
      return report::serialize_gitlab(rows, args.max_complexity_allowed);
    case OutputFormat::Sarif:
      return report::serialize_sarif(rows, args.max_complexity_allowed);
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
  if (parsed.has_diff || parsed.has_diff_only || parsed.has_cache_dir ||
      (parsed.has_staged && parsed.args.staged) ||
      (parsed.has_snapshot_create && parsed.args.snapshot_create) ||
      (parsed.has_snapshot_ignore && parsed.args.snapshot_ignore)) {
    std::string option = "--diff";
    if (parsed.has_diff_only)
      option = "--diff-only";
    else if (parsed.has_cache_dir)
      option = "--cache-dir";
    else if (parsed.has_staged)
      option = "--staged";
    else if (parsed.has_snapshot_create)
      option = "--snapshot-create";
    else if (parsed.has_snapshot_ignore)
      option = "--snapshot-ignore";
    cli_helpers::print_error(option +
                             " is not implemented yet (tracked in #53)");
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

  bool any_exceeds = report::any_exceeds(
    all_rows, cli_args.max_complexity_allowed, cli_args.ignore_complexity);
  const int exit_code = had_failure ? 1 : (any_exceeds ? 1 : 0);

  if (to_stdout) {
    const std::string content =
      render_format(effective_formats[0], all_rows, cli_args);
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
        render_format(output.format, all_rows, cli_args);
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

  ts_parser_delete(parser);

  return exit_code;
}
