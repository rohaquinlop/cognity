#ifndef COGNITY_CONFIG_H
#define COGNITY_CONFIG_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "./cli_arguments.h"

constexpr std::size_t kMaxConfigBytes =
  static_cast<std::size_t>(4 * 1024 * 1024);

enum class LspDiagnosticRange : std::uint8_t { Name, Function };

struct LspSettings {
  bool diagnostics = true;
  LspDiagnosticRange diagnostic_range = LspDiagnosticRange::Name;
  bool workspace_diagnostics = false;
};

struct ConfigPresence {
  bool paths = false;
  bool excludes = false;
  bool max_complexity = false;
  bool quiet = false;
  bool ignore_complexity = false;
  bool detail = false;
  bool sort = false;
  bool output_csv = false;
  bool output_json = false;
  bool output_formats = false;
  bool failed = false;
  bool color = false;
  bool no_ignore = false;
  bool report_ignored = false;
  bool force_exclude = false;
  bool max_fn_width = false;
  bool languages = false;
  bool check_script = false;
  bool snapshot_create = false;
  bool snapshot_ignore = false;
  bool select = false;
  bool ignore = false;
  bool suggest_refactors = false;
  bool fix = false;
  bool dry_run = false;
  bool explain = false;
};

struct LoadedConfig {
  bool loaded = false;      // true if a config file was found and validated
  std::string source_path;  // the config file that was applied
  CLI_ARGUMENTS
  args{};  // values parsed (only meaningful where present.* = true)
  ConfigPresence present{};  // which keys were explicitly provided
  LspSettings lsp{};
  // Compatibility path and diff settings, validated before use.
  std::optional<std::string> output;
  std::optional<std::string> cache_dir;
  bool cache_dir_not_string = false;
  std::optional<std::string> diff_branch;
  std::optional<bool> diff_staged;
  std::vector<std::string> deferred_keys;
};

enum class ConfigFileKind : std::uint8_t {
  CompatToml,
  DotCompatToml,
  PyprojectToml,
  CognityToml,
  Named,
};

struct ConfigCandidate {
  std::string path;
  ConfigFileKind kind;
};

// Config files searched in the invocation directory, in precedence order.
// Cognity config is first by default; compatibility mode keeps the
// compatibility files first. Only existing paths are returned.
std::vector<ConfigCandidate> config_candidates(
  const std::string& invocation_directory, bool compat_complexipy = false);

struct ConfigLoadOptions {
  bool isolated = false;
  std::optional<std::string> config_path;
  bool compat_complexipy = false;
};

struct ConfigLoadResult {
  LoadedConfig config;
  std::vector<std::string> warnings;
  std::string error;  // set when an explicit --config file fails
};

// Discover and load the first valid config file for the invocation directory.
// With isolated=true no config file is read. With config_path set only that
// file is read: a file named pyproject.toml uses its compatibility section,
// any other file is read whole. Warnings describe skipped files and shadowed
// lower-precedence files.
ConfigLoadResult load_config(const std::string& invocation_directory,
                             const ConfigLoadOptions& options = {});

struct ConfigResolutionResult {
  bool ok = true;
  CLI_ARGUMENTS args{};
  std::vector<std::string> warnings;
  std::string error;
  std::string source_path;
  bool loaded = false;
  LoadedConfig config{};
};

// Load the config and merge CLI arguments over it. Config values are validated
// before use. Config paths must stay inside the invocation directory unless
// the CLI supplied paths. The returned warnings must be shown to the user.
ConfigResolutionResult resolve_config(const std::string& invocation_directory,
                                      const ConfigLoadOptions& options,
                                      const CLI_PARSE_RESULT& parsed);

// Backward-compatible single-file loader. Supports the same TOML syntax and
// keys as load_config, with pyproject.toml read from its compatibility section.
// Invalid files return an unloaded config. New code should use load_config or
// resolve_config.
LoadedConfig load_cognity_toml(const std::string& filepath);

#endif
