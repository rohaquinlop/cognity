#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "../include/cli_helpers.h"
#include "../include/compatibility.h"
#include "../include/config.h"
#include "../include/config_internal.h"
#include "../include/gsg.h"
#include "../include/languages.h"
#include "../include/path_utils.h"

using std::string;

namespace {

namespace fs = std::filesystem;
using namespace config_detail;

static bool is_pyproject_path(const std::vector<std::string>& path) {
  return path.size() >= 2 && path[0] == compatibility::kPyprojectTool &&
         path[1] == compatibility::kName;
}

static bool has_pyproject_section(const TomlDocument& doc) {
  for (const auto& table : doc.tables)
    if (is_pyproject_path(table)) return true;
  for (const auto& entry : doc.entries)
    if (is_pyproject_path(entry.path)) return true;
  return false;
}

static bool invalid_value(std::string& error, const std::string& key,
                          SourceLocation loc) {
  error = "invalid value for \"" + key + "\" at line " +
          std::to_string(loc.line) + ", column " + std::to_string(loc.column);
  return false;
}

static bool read_string(const TomlValue& value, std::string& out,
                        std::string& error, const std::string& key) {
  if (value.kind != TomlKind::String)
    return invalid_value(error, key, value.loc);
  out = value.string_value;
  return true;
}

static bool read_bool(const TomlValue& value, bool& out, std::string& error,
                      const std::string& key) {
  if (value.kind != TomlKind::Bool) return invalid_value(error, key, value.loc);
  out = value.bool_value;
  return true;
}

static bool read_nonnegative_int(const TomlValue& value, int& out,
                                 std::string& error, const std::string& key) {
  if (value.kind != TomlKind::Integer || value.integer_value < 0 ||
      value.integer_value > std::numeric_limits<int>::max())
    return invalid_value(error, key, value.loc);
  out = static_cast<int>(value.integer_value);
  return true;
}

static bool read_string_or_list(const TomlValue& value,
                                std::vector<std::string>& out,
                                std::string& error, const std::string& key) {
  if (value.kind == TomlKind::String) {
    out.push_back(value.string_value);
    return true;
  }
  if (value.kind != TomlKind::Array)
    return invalid_value(error, key, value.loc);
  for (const auto& item : value.array_values) {
    if (item.kind != TomlKind::String)
      return invalid_value(error, key, item.loc);
    out.push_back(item.string_value);
  }
  return true;
}

static bool read_string_list_or_csv(const TomlValue& value,
                                    std::vector<std::string>& out,
                                    std::string& error,
                                    const std::string& key) {
  if (value.kind == TomlKind::String) {
    for (auto& token : split_csv(value.string_value))
      out.push_back(std::move(token));
    return true;
  }
  return read_string_or_list(value, out, error, key);
}

static bool read_bool_setting(const TomlValue& value, bool& target,
                              std::string& error, const std::string& label) {
  bool parsed = false;
  if (!read_bool(value, parsed, error, label)) return false;
  target = parsed;
  return true;
}

static bool read_lsp_diagnostic_range(const TomlValue& value, LspSettings& lsp,
                                      std::string& error,
                                      const std::string& label) {
  string text;
  if (!read_string(value, text, error, label)) return false;
  const string lower = to_lower(text);
  if (lower == "name")
    lsp.diagnostic_range = LspDiagnosticRange::Name;
  else if (lower == "function")
    lsp.diagnostic_range = LspDiagnosticRange::Function;
  else
    return invalid_value(error, label, value.loc);
  return true;
}

static bool validate_lsp_choice(const TomlValue& value,
                                const std::string& label, std::string& error,
                                std::initializer_list<const char*> allowed) {
  string text;
  if (!read_string(value, text, error, label)) return false;
  const string lower = to_lower(text);
  for (const char* choice : allowed) {
    if (lower == choice) return true;
  }
  return invalid_value(error, label, value.loc);
}

static bool apply_lsp_entry(const std::string& raw_key, const TomlValue& value,
                            LspSettings& lsp, std::string& error) {
  const string key = normalize_key(raw_key);
  const std::string label = "lsp." + raw_key;
  if (key == "diagnostics")
    return read_bool_setting(value, lsp.diagnostics, error, label);
  if (key == "diagnostic_range")
    return read_lsp_diagnostic_range(value, lsp, error, label);
  if (key == "workspace_diagnostics")
    return read_bool_setting(value, lsp.workspace_diagnostics, error, label);
  if (key == "inlay_hints")
    return validate_lsp_choice(value, label, error,
                               {"always", "threshold", "never"});
  if (key == "per_line_hints") {
    bool ignored = false;
    return read_bool(value, ignored, error, label);
  }
  if (key == "hover")
    return validate_lsp_choice(value, label, error,
                               {"signature", "function", "never"});
  return true;
}

enum class KeyApplyResult : std::uint8_t { NotHandled, Ok, Error };

KeyApplyResult key_result(bool ok) {
  return ok ? KeyApplyResult::Ok : KeyApplyResult::Error;
}

bool assign_bool_key(const TomlValue& value, bool& target, bool& present,
                     std::string& error, const std::string& raw_key) {
  bool parsed = false;
  if (!read_bool(value, parsed, error, raw_key)) return false;
  target = parsed;
  present = true;
  return true;
}

bool assign_nonnegative_int_key(const TomlValue& value, int& target,
                                bool& present, std::string& error,
                                const std::string& raw_key) {
  int parsed = 0;
  if (!read_nonnegative_int(value, parsed, error, raw_key)) return false;
  target = parsed;
  present = true;
  return true;
}

bool assign_csv_list_key(const TomlValue& value, std::vector<string>& target,
                         bool& present, std::string& error,
                         const std::string& raw_key) {
  std::vector<string> values;
  if (!read_string_list_or_csv(value, values, error, raw_key)) return false;
  target = std::move(values);
  present = true;
  return true;
}

KeyApplyResult apply_path_and_width_keys(const string& key,
                                         const std::string& raw_key,
                                         const TomlValue& value,
                                         LoadedConfig& cfg,
                                         std::string& error) {
  if (key == "paths")
    return key_result(assign_csv_list_key(value, cfg.args.paths,
                                          cfg.present.paths, error, raw_key));
  if (key == "exclude" || key == "excludes")
    return key_result(assign_csv_list_key(
      value, cfg.args.excludes, cfg.present.excludes, error, raw_key));
  if (key == "max_fn_width" || key == "max_function_width")
    return key_result(
      assign_nonnegative_int_key(value, cfg.args.max_function_width,
                                 cfg.present.max_fn_width, error, raw_key));
  return KeyApplyResult::NotHandled;
}

KeyApplyResult apply_basic_flag_keys(const string& key,
                                     const std::string& raw_key,
                                     const TomlValue& value, LoadedConfig& cfg,
                                     std::string& error) {
  if (key == "max_complexity" || key == "max_complexity_allowed")
    return key_result(
      assign_nonnegative_int_key(value, cfg.args.max_complexity_allowed,
                                 cfg.present.max_complexity, error, raw_key));
  if (key == "quiet")
    return key_result(assign_bool_key(value, cfg.args.quiet, cfg.present.quiet,
                                      error, raw_key));
  if (key == "ignore_complexity")
    return key_result(assign_bool_key(value, cfg.args.ignore_complexity,
                                      cfg.present.ignore_complexity, error,
                                      raw_key));
  if (key == "check_script")
    return key_result(assign_bool_key(
      value, cfg.args.check_script, cfg.present.check_script, error, raw_key));
  if (key == "output_csv")
    return key_result(assign_bool_key(value, cfg.args.output_csv,
                                      cfg.present.output_csv, error, raw_key));
  if (key == "output_json")
    return key_result(assign_bool_key(value, cfg.args.output_json,
                                      cfg.present.output_json, error, raw_key));
  return KeyApplyResult::NotHandled;
}

KeyApplyResult apply_simple_bool_keys(const string& key,
                                      const std::string& raw_key,
                                      const TomlValue& value, LoadedConfig& cfg,
                                      std::string& error) {
  if (key == "snapshot_create")
    return key_result(assign_bool_key(value, cfg.args.snapshot_create,
                                      cfg.present.snapshot_create, error,
                                      raw_key));
  if (key == "snapshot_ignore")
    return key_result(assign_bool_key(value, cfg.args.snapshot_ignore,
                                      cfg.present.snapshot_ignore, error,
                                      raw_key));
  if (key == "failed")
    return key_result(assign_bool_key(value, cfg.args.failed,
                                      cfg.present.failed, error, raw_key));
  if (key == "no_ignore")
    return key_result(assign_bool_key(value, cfg.args.no_ignore,
                                      cfg.present.no_ignore, error, raw_key));
  if (key == "report_ignored")
    return key_result(assign_bool_key(value, cfg.args.report_ignored,
                                      cfg.present.report_ignored, error,
                                      raw_key));
  if (key == "force_exclude")
    return key_result(assign_bool_key(value, cfg.args.force_exclude,
                                      cfg.present.force_exclude, error,
                                      raw_key));
  if (key == "plain") {
    bool ignored = false;
    return key_result(read_bool(value, ignored, error, raw_key));
  }
  return KeyApplyResult::NotHandled;
}

bool parse_detail_setting(const TomlValue& value, const std::string& raw_key,
                          LoadedConfig& cfg, std::string& error) {
  string text;
  if (!read_string(value, text, error, raw_key)) return false;
  const string lower = to_lower(text);
  if (lower == "low")
    cfg.args.detail = LOW;
  else if (lower == "normal")
    cfg.args.detail = NORMAL;
  else
    return invalid_value(error, raw_key, value.loc);
  cfg.present.detail = true;
  return true;
}

bool parse_sort_setting(const TomlValue& value, const std::string& raw_key,
                        LoadedConfig& cfg, std::string& error) {
  string text;
  if (!read_string(value, text, error, raw_key)) return false;
  const string lower = to_lower(text);
  if (lower == "asc")
    cfg.args.sort = ASC;
  else if (lower == "desc")
    cfg.args.sort = DESC;
  else if (lower == "name" || lower == "file_name")
    cfg.args.sort = NAME;
  else
    return invalid_value(error, raw_key, value.loc);
  cfg.present.sort = true;
  return true;
}

bool parse_color_setting(const TomlValue& value, const std::string& raw_key,
                         LoadedConfig& cfg, std::string& error) {
  string text;
  if (!read_string(value, text, error, raw_key)) return false;
  const string lower = to_lower(text);
  if (lower == "auto")
    cfg.args.color = ColorMode::Auto;
  else if (lower == "yes")
    cfg.args.color = ColorMode::Yes;
  else if (lower == "no")
    cfg.args.color = ColorMode::No;
  else
    return invalid_value(error, raw_key, value.loc);
  cfg.present.color = true;
  return true;
}

KeyApplyResult apply_mode_keys(const string& key, const std::string& raw_key,
                               const TomlValue& value, LoadedConfig& cfg,
                               std::string& error) {
  if (key == "detail")
    return key_result(parse_detail_setting(value, raw_key, cfg, error));
  if (key == "sort")
    return key_result(parse_sort_setting(value, raw_key, cfg, error));
  if (key == "color")
    return key_result(parse_color_setting(value, raw_key, cfg, error));
  return KeyApplyResult::NotHandled;
}

bool apply_language_key(const std::string& raw_key, const TomlValue& value,
                        LoadedConfig& cfg, std::string& error) {
  std::vector<string> tokens;
  if (!read_string_list_or_csv(value, tokens, error, raw_key)) return false;
  std::vector<Language> languages;
  for (const auto& token : tokens) {
    if (token.empty()) return invalid_value(error, raw_key, value.loc);
    Language lang = language_from_token(token);
    if (lang == Language::Unknown)
      return invalid_value(error, raw_key, value.loc);
    if (std::ranges::find(languages, lang) == languages.end())
      languages.push_back(lang);
  }
  cfg.args.languages = std::move(languages);
  cfg.present.languages = !cfg.args.languages.empty();
  return true;
}

bool apply_select_ignore_key(const string& key, const std::string& raw_key,
                             const TomlValue& value, LoadedConfig& cfg,
                             std::string& error) {
  std::vector<string> values;
  if (!read_string_or_list(value, values, error, raw_key)) return false;
  if (key == "select") {
    cfg.args.select = std::move(values);
    cfg.present.select = true;
  } else {
    cfg.args.ignore = std::move(values);
    cfg.present.ignore = true;
  }
  return true;
}

bool parse_output_format_value(const string& raw_format,
                               const std::string& raw_key,
                               const TomlValue& value, std::string& error,
                               bool& csv, bool& json,
                               std::vector<OutputFormat>& parsed_formats) {
  string format = to_lower(raw_format);
  if (format == "csv") {
    csv = true;
    parsed_formats.push_back(OutputFormat::Csv);
    return true;
  }
  if (format == "json") {
    json = true;
    parsed_formats.push_back(OutputFormat::Json);
    return true;
  }
  if (format == "gitlab") {
    parsed_formats.push_back(OutputFormat::Gitlab);
    return true;
  }
  if (format == "sarif") {
    parsed_formats.push_back(OutputFormat::Sarif);
    return true;
  }
  return invalid_value(error, raw_key, value.loc);
}

bool apply_output_format_key(const std::string& raw_key, const TomlValue& value,
                             LoadedConfig& cfg, std::string& error) {
  std::vector<string> formats;
  if (!read_string_or_list(value, formats, error, raw_key)) return false;
  std::vector<OutputFormat> parsed_formats;
  bool csv = false;
  bool json = false;
  for (const auto& raw_format : formats) {
    if (!parse_output_format_value(raw_format, raw_key, value, error, csv, json,
                                   parsed_formats))
      return false;
  }
  cfg.args.output_formats = std::move(parsed_formats);
  cfg.args.output_csv = csv;
  cfg.args.output_json = json;
  cfg.present.output_csv = true;
  cfg.present.output_json = true;
  cfg.present.output_formats = true;
  return true;
}

bool apply_output_key(const std::string& raw_key, const TomlValue& value,
                      LoadedConfig& cfg, std::string& error) {
  string text;
  if (!read_string(value, text, error, raw_key)) return false;
  cfg.output = std::move(text);
  return true;
}

KeyApplyResult apply_cache_dir_key(const string& key, const TomlValue& value,
                                   LoadedConfig& cfg) {
  if (key != "cache_dir") return KeyApplyResult::NotHandled;
  if (value.kind != TomlKind::String) {
    cfg.cache_dir.reset();
    cfg.cache_dir_not_string = true;
    return KeyApplyResult::Ok;
  }
  cfg.cache_dir_not_string = false;
  cfg.cache_dir = value.string_value;
  return KeyApplyResult::Ok;
}

bool apply_lsp_table_key(const std::string& raw_key, const TomlValue& value,
                         LoadedConfig& cfg, std::string& error) {
  if (value.kind != TomlKind::Table)
    return invalid_value(error, raw_key, value.loc);
  for (const auto& [name, item] : value.table_values) {
    if (!apply_lsp_entry(name, item, cfg.lsp, error)) return false;
  }
  return true;
}

bool apply_diff_table_key(const std::string& raw_key, const TomlValue& value,
                          LoadedConfig& cfg, std::string& error) {
  if (value.kind != TomlKind::Table)
    return invalid_value(error, raw_key, value.loc);
  for (const auto& [name, item] : value.table_values) {
    const string nested = normalize_key(name);
    if (nested == "branch") {
      string text;
      if (!read_string(item, text, error, "branch")) return false;
      cfg.diff_branch = std::move(text);
    } else if (nested == "staged") {
      bool parsed = false;
      if (!read_bool(item, parsed, error, "staged")) return false;
      cfg.diff_staged = parsed;
    }
  }
  return true;
}

KeyApplyResult apply_table_keys(const string& key, const std::string& raw_key,
                                const TomlValue& value, LoadedConfig& cfg,
                                std::string& error) {
  if (key == "cache_dir") return apply_cache_dir_key(key, value, cfg);
  if (key == "lsp")
    return key_result(apply_lsp_table_key(raw_key, value, cfg, error));
  if (key == "diff")
    return key_result(apply_diff_table_key(raw_key, value, cfg, error));
  return KeyApplyResult::NotHandled;
}

KeyApplyResult apply_list_and_output_keys(const string& key,
                                          const std::string& raw_key,
                                          const TomlValue& value,
                                          LoadedConfig& cfg,
                                          std::string& error) {
  if (key == "lang" || key == "languages")
    return key_result(apply_language_key(raw_key, value, cfg, error));
  if (key == "select" || key == "ignore")
    return key_result(apply_select_ignore_key(key, raw_key, value, cfg, error));
  if (key == "output_format")
    return key_result(apply_output_format_key(raw_key, value, cfg, error));
  if (key == "output")
    return key_result(apply_output_key(raw_key, value, cfg, error));
  return KeyApplyResult::NotHandled;
}

static bool apply_top_level_key(const std::string& raw_key,
                                const TomlValue& value, LoadedConfig& cfg,
                                std::string& error) {
  const string key = normalize_key(raw_key);
  KeyApplyResult result =
    apply_path_and_width_keys(key, raw_key, value, cfg, error);
  if (result != KeyApplyResult::NotHandled) return result == KeyApplyResult::Ok;
  result = apply_basic_flag_keys(key, raw_key, value, cfg, error);
  if (result != KeyApplyResult::NotHandled) return result == KeyApplyResult::Ok;
  result = apply_simple_bool_keys(key, raw_key, value, cfg, error);
  if (result != KeyApplyResult::NotHandled) return result == KeyApplyResult::Ok;
  result = apply_mode_keys(key, raw_key, value, cfg, error);
  if (result != KeyApplyResult::NotHandled) return result == KeyApplyResult::Ok;
  result = apply_list_and_output_keys(key, raw_key, value, cfg, error);
  if (result != KeyApplyResult::NotHandled) return result == KeyApplyResult::Ok;
  result = apply_table_keys(key, raw_key, value, cfg, error);
  if (result != KeyApplyResult::NotHandled) return result == KeyApplyResult::Ok;
  return true;
}

static bool apply_nested_key(const std::vector<std::string>& effective,
                             const TomlValue& value, LoadedConfig& cfg,
                             std::string& error) {
  if (effective.size() != 2) return true;
  const string section = normalize_key(effective[0]);
  if (section == "lsp")
    return apply_lsp_entry(effective[1], value, cfg.lsp, error);
  if (section != "diff") return true;
  const string key = normalize_key(effective[1]);
  if (key == "branch") {
    string text;
    if (!read_string(value, text, error, effective[0] + "." + effective[1]))
      return false;
    cfg.diff_branch = std::move(text);
  } else if (key == "staged") {
    bool parsed = false;
    if (!read_bool(value, parsed, error, effective[0] + "." + effective[1]))
      return false;
    cfg.diff_staged = parsed;
  }
  return true;
}

static bool apply_pyproject_tool_table(const TomlValue& value,
                                       LoadedConfig& cfg, std::string& error) {
  if (value.kind != TomlKind::Table) {
    error = std::string("invalid value for \"") +
            compatibility::kPyprojectSection + "\" at line " +
            std::to_string(value.loc.line) + ", column " +
            std::to_string(value.loc.column);
    return false;
  }
  for (const auto& [name, item] : value.table_values) {
    if (!apply_top_level_key(name, item, cfg, error)) return false;
  }
  return true;
}

static bool apply_document_entry(const TomlEntry& entry, ConfigFileKind kind,
                                 LoadedConfig& cfg, std::string& error) {
  if (kind == ConfigFileKind::PyprojectToml && !is_pyproject_path(entry.path))
    return true;
  std::vector<std::string> effective = entry.path;
  if (kind == ConfigFileKind::PyprojectToml) {
    effective.assign(entry.path.begin() + 2, entry.path.end());
    if (effective.empty())
      return apply_pyproject_tool_table(entry.value, cfg, error);
  }
  if (effective.empty()) return true;
  if (effective.size() == 1)
    return apply_top_level_key(effective[0], entry.value, cfg, error);
  return apply_nested_key(effective, entry.value, cfg, error);
}

static bool apply_config_document(const TomlDocument& doc, ConfigFileKind kind,
                                  LoadedConfig& cfg, std::string& error) {
  for (const auto& entry : doc.entries) {
    if (!apply_document_entry(entry, kind, cfg, error)) return false;
  }
  return true;
}

static bool path_within_root(const fs::path& path,
                             const std::optional<fs::path>& root,
                             std::string& error, bool& missing) {
  if (!root.has_value()) return true;
  std::error_code ec;
  fs::path canonical_root = fs::canonical(*root, ec);
  if (ec) {
    error = "cannot resolve the project directory";
    return false;
  }
  fs::path canonical_path = fs::canonical(path, ec);
  if (ec) {
    std::error_code exists_ec;
    if (!fs::exists(path, exists_ec) || exists_ec) {
      missing = true;
      return false;
    }
    error = "cannot resolve path";
    return false;
  }
  if (!path_utils::path_within_components(canonical_root, canonical_path)) {
    error = "resolves outside the project directory";
    return false;
  }
  return true;
}

static bool read_file_content(std::ifstream& in, std::uintmax_t size,
                              std::string& text, std::string& error) {
  text.reserve(
    static_cast<size_t>(std::min<std::uintmax_t>(size, kMaxConfigBytes)));
  std::array<char, 8192> buffer{};
  size_t total = 0;
  while (in) {
    in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    std::streamsize count = in.gcount();
    if (count <= 0) break;
    total += static_cast<size_t>(count);
    if (total > kMaxConfigBytes) {
      error = "is larger than 4 MiB";
      return false;
    }
    text.append(buffer.data(), static_cast<size_t>(count));
  }
  if (in.bad()) {
    error = "cannot be read";
    return false;
  }
  return true;
}

static bool read_bounded_file(const fs::path& path,
                              const std::optional<fs::path>& root,
                              std::string& content, std::string& error,
                              bool& missing) {
  missing = false;
  content.clear();
  if (!path_within_root(path, root, error, missing)) return false;

  std::error_code ec;
  fs::file_status status = fs::status(path, ec);
  if (ec || !fs::exists(status)) {
    missing = true;
    return false;
  }
  if (!fs::is_regular_file(status)) {
    error = "is not a regular file";
    return false;
  }

  std::uintmax_t size = fs::file_size(path, ec);
  if (ec) {
    error = "cannot read file size";
    return false;
  }
  if (size > kMaxConfigBytes) {
    error = "is larger than 4 MiB";
    return false;
  }

  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) {
    error = "cannot be opened";
    return false;
  }
  string text;
  if (!read_file_content(in, size, text, error)) return false;
  if (!valid_utf8(text)) {
    error = "is not valid UTF-8";
    return false;
  }
  content = std::move(text);
  return true;
}

enum class CandidateOutcome : std::uint8_t {
  Found,
  NoContent,
  NoSection,
  Error,
};

static CandidateOutcome load_candidate(const fs::path& display_path,
                                       const fs::path& actual_path,
                                       ConfigFileKind kind,
                                       const std::optional<fs::path>& root,
                                       LoadedConfig& out, string& message) {
  string content;
  string read_error;
  bool missing = false;
  if (!read_bounded_file(actual_path, root, content, read_error, missing)) {
    if (missing) return CandidateOutcome::NoContent;
    message = "Skipped " + display_path.string() + ": " + read_error;
    return CandidateOutcome::Error;
  }

  TomlDocument doc;
  string parse_error;
  if (!parse_toml(content, doc, parse_error)) {
    message = "Failed to parse " + display_path.string() + ": " + parse_error;
    return CandidateOutcome::Error;
  }

  if (kind == ConfigFileKind::PyprojectToml && !has_pyproject_section(doc)) {
    return CandidateOutcome::NoSection;
  }

  LoadedConfig parsed_cfg;
  parsed_cfg.loaded = true;
  parsed_cfg.source_path = display_path.string();
  string validation_error;
  if (!apply_config_document(doc, kind, parsed_cfg, validation_error)) {
    message =
      "Invalid config in " + display_path.string() + ": " + validation_error;
    return CandidateOutcome::Error;
  }
  out = std::move(parsed_cfg);
  return CandidateOutcome::Found;
}

static bool candidate_holds_settings(const fs::path& path, ConfigFileKind kind,
                                     const std::optional<fs::path>& root) {
  string content;
  string read_error;
  bool missing = false;
  if (!read_bounded_file(path, root, content, read_error, missing))
    return false;
  TomlDocument doc;
  string parse_error;
  if (!parse_toml(content, doc, parse_error)) return false;
  if (kind == ConfigFileKind::PyprojectToml && !has_pyproject_section(doc))
    return false;
  return true;
}

static std::string join_display_path(const std::string& directory,
                                     const std::string& name) {
  fs::path base = directory.empty() ? fs::path(".") : fs::path(directory);
  fs::path joined = (base / name).lexically_normal();
  return joined.string();
}

static ConfigFileKind kind_for_name(const std::string& name) {
  if (name == compatibility::kConfigToml) return ConfigFileKind::CompatToml;
  if (name == compatibility::kDotConfigToml)
    return ConfigFileKind::DotCompatToml;
  if (name == "pyproject.toml") return ConfigFileKind::PyprojectToml;
  if (name == "cognity.toml") return ConfigFileKind::CognityToml;
  return ConfigFileKind::Named;
}

static ConfigLoadResult load_explicit_config(const std::string& config_path) {
  ConfigLoadResult result;
  fs::path display(config_path.empty() ? std::string(".") : config_path);
  string file_name = display.filename().string();
  ConfigFileKind kind = file_name == "pyproject.toml"
                          ? ConfigFileKind::PyprojectToml
                          : ConfigFileKind::CompatToml;
  LoadedConfig cfg;
  string message;
  CandidateOutcome outcome =
    load_candidate(display, display, kind, std::nullopt, cfg, message);
  if (outcome == CandidateOutcome::NoContent) {
    result.error = "Config file " + display.string() + " does not exist";
    return result;
  }
  if (outcome == CandidateOutcome::NoSection) {
    result.error = display.string() + " has no [" +
                   compatibility::kPyprojectSection + "] section";
    return result;
  }
  if (outcome == CandidateOutcome::Error) {
    result.error = message;
    return result;
  }
  result.config = std::move(cfg);
  return result;
}

static size_t load_config_candidates(const std::string& invocation_directory,
                                     const fs::path& root,
                                     ConfigLoadResult& result,
                                     std::vector<ConfigCandidate>& candidates,
                                     bool compat_complexipy) {
  candidates = config_candidates(invocation_directory, compat_complexipy);
  size_t found_index = candidates.size();
  for (size_t i = 0; i < candidates.size(); ++i) {
    const auto& candidate = candidates[i];
    LoadedConfig cfg;
    string message;
    CandidateOutcome outcome =
      load_candidate(fs::path(candidate.path), fs::path(candidate.path),
                     candidate.kind, root, cfg, message);
    if (outcome == CandidateOutcome::Found) {
      result.config = std::move(cfg);
      found_index = i;
      break;
    }
    if (outcome == CandidateOutcome::Error) result.warnings.push_back(message);
  }
  return found_index;
}

static void append_shadow_warnings(
  const std::vector<ConfigCandidate>& candidates, size_t found_index,
  const fs::path& root, ConfigLoadResult& result) {
  for (size_t i = found_index + 1; i < candidates.size(); ++i) {
    const auto& candidate = candidates[i];
    if (!candidate_holds_settings(fs::path(candidate.path), candidate.kind,
                                  root))
      continue;
    result.warnings.push_back(result.config.source_path +
                              " takes precedence over " + candidate.path +
                              "; config files are not merged, so " +
                              candidate.path + " is not applied");
  }
}

static bool validate_loaded_paths(const LoadedConfig& config,
                                  const CLI_PARSE_RESULT& parsed,
                                  const fs::path& root,
                                  ConfigResolutionResult& result) {
  if (!parsed.has_paths && config.present.paths) {
    for (const auto& path : config.args.paths) {
      if (path_utils::is_within_project(root, fs::path(path))) continue;
      result.ok = false;
      result.error =
        "The 'paths' value \"" + path +
        "\" in the config file points outside the project directory; "
        "pass it on the command line to use a path outside the project";
      return false;
    }
  }
  return true;
}

static bool validate_loaded_output(const LoadedConfig& config,
                                   const CLI_PARSE_RESULT& parsed,
                                   const fs::path& root,
                                   ConfigResolutionResult& result) {
  if (config.output.has_value() && !parsed.has_output &&
      !path_utils::is_within_project(root, fs::path(*config.output))) {
    result.ok = false;
    result.error =
      "The 'output' value \"" + *config.output +
      "\" in the config file points outside the project directory; "
      "pass it on the command line to use a path outside the project";
    return false;
  }
  return true;
}

static bool validate_loaded_cache_dir(const LoadedConfig& config,
                                      const CLI_PARSE_RESULT& parsed,
                                      const fs::path& root,
                                      ConfigResolutionResult& result) {
  if (parsed.has_cache_dir) return true;
  if (config.cache_dir_not_string) {
    result.ok = false;
    result.error =
      "The 'cache-dir' option must be a string in the TOML config file";
    return false;
  }
  if (!config.cache_dir.has_value()) return true;
  if (trim(*config.cache_dir).empty()) {
    result.ok = false;
    result.error =
      "The 'cache-dir' option cannot be an empty string in the TOML config "
      "file";
    return false;
  }
  if (!path_utils::is_within_project(root, fs::path(*config.cache_dir))) {
    result.ok = false;
    result.error =
      "The 'cache-dir' value \"" + *config.cache_dir +
      "\" in the config file points outside the project directory; "
      "pass it on the command line to use a path outside the project";
    return false;
  }
  return true;
}

static bool validate_cli_cache_dir(const CLI_PARSE_RESULT& parsed,
                                   ConfigResolutionResult& result) {
  if (!parsed.has_cache_dir || !trim(parsed.args.cache_dir).empty())
    return true;
  result.ok = false;
  result.error =
    "The 'cache-dir' option cannot be an empty string in the TOML config file";
  return false;
}

static bool reject_option_like_reference(const std::string& reference,
                                         ConfigResolutionResult& result) {
  if (reference.empty() || reference.front() != '-') return true;
  result.ok = false;
  result.error = "The diff reference \"" + reference +
                 "\" starts with '-', so git would read it as an option";
  return false;
}

static void append_config_warnings(const LoadedConfig& config,
                                   const ConfigLoadOptions& options,
                                   const CLI_PARSE_RESULT& parsed,
                                   ConfigResolutionResult& result) {
  std::string source = config.source_path;
  if (!options.config_path.has_value() && fs::path(source).is_relative() &&
      !source.starts_with("./") && !source.starts_with("../"))
    source = "./" + source;
  if (config.present.snapshot_create && config.args.snapshot_create &&
      !parsed.has_snapshot_create) {
    result.warnings.push_back(
      source + " sets snapshot-create = true, so this run rewrites " +
      compatibility::snapshot_file(options.compat_complexipy) +
      " before checking against it, and every current violation passes. "
      "Pass the matching flag, --isolated, or --config <file> to pin the "
      "gate in CI.");
  }
  const bool section_active =
    !(config.diff_branch.has_value() && config.diff_branch->empty());
  if (section_active && config.diff_branch.has_value() &&
      !config.diff_branch->empty() && !parsed.has_diff &&
      !parsed.has_diff_only) {
    const std::string branch = *config.diff_branch;
    result.warnings.push_back(
      source + " sets [diff] branch = \"" + branch +
      "\", so the exit code fails only on functions that regressed or "
      "appeared since that reference, not on every function over the "
      "threshold. Pass the matching flag, --isolated, or --config <file> "
      "to pin the gate in CI.");
  }
  if (section_active && config.diff_staged.has_value() && *config.diff_staged &&
      !parsed.has_staged && !parsed.has_diff_only) {
    result.warnings.push_back(
      source +
      " sets [diff] staged = true, so the exit code checks only the staged "
      "changes, not every function over the threshold. Pass the matching "
      "flag, --isolated, or --config <file> to pin the gate in CI.");
  }
}

}  // namespace

std::vector<ConfigCandidate> config_candidates(
  const std::string& invocation_directory, bool compat_complexipy) {
  static constexpr std::array<const char*, 4> kCognityNames = {
    "cognity.toml", compatibility::kConfigToml, compatibility::kDotConfigToml,
    "pyproject.toml"};
  static constexpr std::array<const char*, 4> kCompatNames = {
    compatibility::kConfigToml, compatibility::kDotConfigToml, "pyproject.toml",
    "cognity.toml"};
  const auto& names = compat_complexipy ? kCompatNames : kCognityNames;
  std::vector<ConfigCandidate> candidates;
  for (const char* name : names) {
    std::string display = join_display_path(invocation_directory, name);
    std::error_code ec;
    if (!fs::exists(fs::path(display), ec) || ec) continue;
    candidates.push_back(
      ConfigCandidate{.path = display, .kind = kind_for_name(name)});
  }
  return candidates;
}

ConfigLoadResult load_config(const std::string& invocation_directory,
                             const ConfigLoadOptions& options) {
  ConfigLoadResult result;
  if (options.isolated) return result;
  if (options.config_path.has_value())
    return load_explicit_config(*options.config_path);
  fs::path root(invocation_directory.empty() ? string(".")
                                             : invocation_directory);
  std::vector<ConfigCandidate> candidates;
  size_t found_index = load_config_candidates(
    invocation_directory, root, result, candidates, options.compat_complexipy);
  if (found_index == candidates.size()) return result;
  append_shadow_warnings(candidates, found_index, root, result);
  return result;
}

ConfigResolutionResult resolve_config(const std::string& invocation_directory,
                                      const ConfigLoadOptions& options,
                                      const CLI_PARSE_RESULT& parsed) {
  ConfigResolutionResult result;
  const bool compat_complexipy =
    options.compat_complexipy || parsed.args.compat_complexipy;
  ConfigLoadOptions load_options = options;
  load_options.compat_complexipy = compat_complexipy;
  ConfigLoadResult loaded = load_config(invocation_directory, load_options);
  result.warnings = std::move(loaded.warnings);
  result.source_path = loaded.config.source_path;
  result.loaded = loaded.config.loaded;
  result.config = loaded.config;
  if (!loaded.error.empty()) {
    result.ok = false;
    result.error = loaded.error;
    return result;
  }

  result.args = cli_helpers::merge_cli_and_config(loaded.config, parsed);
  result.args.compat_complexipy = compat_complexipy;

  if (loaded.config.loaded) {
    fs::path root(invocation_directory.empty() ? string(".")
                                               : invocation_directory);
    if (!validate_loaded_paths(loaded.config, parsed, root, result))
      return result;
    if (!validate_loaded_output(loaded.config, parsed, root, result))
      return result;
    if (!validate_loaded_cache_dir(loaded.config, parsed, root, result))
      return result;
  }
  if (!validate_cli_cache_dir(parsed, result)) return result;
  if (!reject_option_like_reference(result.args.diff, result) ||
      !reject_option_like_reference(result.args.diff_only, result))
    return result;
  if (loaded.config.loaded)
    append_config_warnings(loaded.config, load_options, parsed, result);
  return result;
}

LoadedConfig load_cognity_toml(const std::string& filepath) {
  LoadedConfig cfg;
  fs::path path(filepath);
  string file_name = path.filename().string();
  ConfigFileKind kind = file_name == "pyproject.toml"
                          ? ConfigFileKind::PyprojectToml
                          : ConfigFileKind::CompatToml;
  string message;
  CandidateOutcome outcome =
    load_candidate(path, path, kind, std::nullopt, cfg, message);
  if (outcome == CandidateOutcome::Found) return cfg;
  return LoadedConfig{};
}
