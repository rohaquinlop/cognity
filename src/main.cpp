#include <algorithm>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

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

static unsigned int line_for_end_byte(const std::string& code,
                                      uint32_t end_byte) {
  size_t limit = std::min<size_t>(end_byte, code.size());
  unsigned int line = 1;
  for (size_t i = 0; i < limit; ++i) {
    if (code[i] == '\r') {
      ++line;
      if (i + 1 < limit && code[i + 1] == '\n') ++i;
    } else if (code[i] == '\n') {
      ++line;
    }
  }
  return line;
}

static std::vector<unsigned int> compute_function_line_ends(
  const std::string& source_code, TSParser* parser, Language lang,
  std::string_view path, const std::vector<FunctionComplexity>& functions) {
  std::vector<unsigned int> ends(functions.size(), 0);
  for (size_t i = 0; i < functions.size(); ++i) ends[i] = functions[i].row + 1;
  const LanguageInfo* info = language_info(lang);
  if (info == nullptr) return ends;
  std::string decoded;
  try {
    decoded = decode_source(source_code, lang);
  } catch (...) {
    return ends;
  }
  ts_parser_set_language(parser, info->grammar(path));
  TSTree* tree = ts_parser_parse_string(parser, nullptr, decoded.data(),
                                        static_cast<uint32_t>(decoded.size()));
  if (tree == nullptr) return ends;
  TSNode root_node = ts_tree_root_node(tree);
  auto builder = info->make_builder();
  auto nodes = builder->build_functions(root_node, decoded);
  size_t matched = std::min(nodes.size(), functions.size());
  for (size_t i = 0; i < matched; ++i) {
    uint32_t end = nodes[i].loc.end_byte;
    if (end > 0) ends[i] = line_for_end_byte(decoded, end);
  }
  ts_tree_delete(tree);
  for (size_t i = matched; i < functions.size(); ++i) {
    if (functions[i].name == "<module>") {
      ends[i] = count_source_lines(decoded);
    }
  }
  return ends;
}

int main(int argc, char** argv) {
  std::vector<std::string> args = args_to_string(argv, argc);
  CLI_PARSE_RESULT parsed;
  try {
    parsed = parse_arguments_relaxed(args);
  } catch (const std::invalid_argument& e) {
    cli_helpers::print_error(e.what());
    return 1;
  }

  if (parsed.has_help && parsed.args.show_help) {
    cli_helpers::print_usage();
    return 0;
  }

  if (parsed.has_version && parsed.args.show_version) {
    cli_helpers::print_version();
    return 0;
  }

  // Resolve config + CLI (CLI overrides) and validate config values.
  ConfigResolutionResult resolution = resolve_config(".", {}, parsed);
  for (const auto& warning : resolution.warnings) {
    std::cerr << "Warning: " << warning << '\n';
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

  TSParser* parser = ts_parser_new();
  std::string source_code;

  std::vector<std::string> files;
  collect_source_files(cli_args.paths, cli_args.languages, cli_args.excludes,
                       files);
  if (files.empty()) {
    cli_helpers::print_error("No matching source files found");
    ts_parser_delete(parser);
    return 1;
  }

  std::vector<report::Row> all_rows;
  bool had_failure = false;
  const bool need_line_ends = !cli_args.quiet && cli_args.output_json;

  for (std::string& path : files) {
    Language lang = language_from_path(path);
    const LanguageInfo* info = language_info(lang);
    if (info == nullptr) continue;
    ts_parser_set_language(parser, info->grammar(path));
    std::vector<FunctionComplexity> functions_complexity;
    try {
      source_code = load_file_content(path);
    } catch (const std::runtime_error& e) {
      cli_helpers::print_error(e.what());
      had_failure = true;
      continue;
    }
    try {
      functions_complexity = functions_complexity_file(
        source_code, parser, lang, cli_args.check_script);
    } catch (const std::runtime_error& e) {
      cli_helpers::print_error("Failed to process " + path + ": " + e.what());
      had_failure = true;
      continue;
    }
    std::map<std::pair<unsigned int, std::string>, unsigned int>
      line_ends_by_key;
    if (need_line_ends && !functions_complexity.empty()) {
      auto line_ends = compute_function_line_ends(source_code, parser, lang,
                                                  path, functions_complexity);
      for (size_t i = 0; i < functions_complexity.size(); ++i) {
        line_ends_by_key[{functions_complexity[i].row,
                          functions_complexity[i].name}] = line_ends[i];
      }
    }
    report::sort_functions(functions_complexity, cli_args.sort);

    for (const auto& fn : functions_complexity) {
      unsigned int line_end = 0;
      if (need_line_ends) {
        auto it = line_ends_by_key.find({fn.row, fn.name});
        if (it != line_ends_by_key.end()) line_end = it->second;
      }
      all_rows.push_back(
        report::Row{.file = path, .fn = fn, .line_end = line_end});
    }
  }

  bool any_exceeds = report::any_exceeds(
    all_rows, cli_args.max_complexity_allowed, cli_args.ignore_complexity);

  auto rows_cmp_name = [](const report::Row& a, const report::Row& b) {
    if (a.file != b.file) return a.file < b.file;
    if (a.fn.name != b.fn.name) return a.fn.name < b.fn.name;
    return a.fn.row < b.fn.row;
  };

  const int exit_code = had_failure ? 1 : (any_exceeds ? 2 : 0);

  // Quiet mode suppresses all normal output (table/JSON/CSV). Exit code only.
  if (cli_args.quiet) {
    ts_parser_delete(parser);
    return exit_code;
  }

  if (cli_args.output_json) {
    report::print_json(all_rows, cli_args.sort, cli_args.max_complexity_allowed,
                       cli_args.ignore_complexity, cli_args.detail);
    ts_parser_delete(parser);
    return exit_code;
  }

  if (cli_args.output_csv) {
    report::print_csv(all_rows, cli_args.sort, cli_args.max_complexity_allowed,
                      cli_args.ignore_complexity, cli_args.detail);
    ts_parser_delete(parser);
    return exit_code;
  }

  report::print_table(all_rows, cli_args.sort, cli_args.max_function_width,
                      cli_args.max_complexity_allowed,
                      cli_args.ignore_complexity, cli_args.quiet,
                      cli_args.detail);

  ts_parser_delete(parser);

  return exit_code;
}
