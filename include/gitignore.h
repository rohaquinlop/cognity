#ifndef GITIGNORE_H
#define GITIGNORE_H

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ignore {

enum class RuleKind : std::uint8_t {
  Ignore,
  GitIgnore,
  Exclude,
};

struct Rule {
  std::string pattern;     // normalized pattern without leading '!'
  bool negated = false;    // true if pattern began with '!'
  bool dir_only = false;   // true if pattern ended with '/'
  bool has_slash = false;  // true if pattern contains '/'
  bool anchored = false;   // true if pattern began with '/'
};

struct RulesFile {
  std::filesystem::path base;  // directory containing this ignore file
  std::filesystem::path canonical_base;  // resolved base for path matching
  std::vector<Rule> rules;               // in order
  RuleKind kind = RuleKind::GitIgnore;
};

enum class MatchResult : std::uint8_t {
  None,
  Ignored,
  Whitelisted,
};

// Match one glob pattern against a slash-separated path. Supports '*', '?',
// '**' components, character classes, and backslash escapes.
bool glob_match(const std::string& pattern, const std::string& text);

// Parse a single ignore file. Returns empty rules if the file is absent.
RulesFile load_rules_file(const std::filesystem::path& base,
                          const std::filesystem::path& file, RuleKind kind);

// Load rules from <dir>/.ignore and <dir>/.gitignore if present.
std::vector<RulesFile> load_rules_for_dir_all(const std::filesystem::path& dir);

// Load rules from <dir>/.gitignore if present. Returns empty rules if none.
RulesFile load_rules_for_dir(const std::filesystem::path& dir);

// Determine whether path is ignored, whitelisted, or unmatched by the
// cumulative rules on the stack. The stack must be ordered from higher-level
// directory to the current one.
MatchResult match_path(const std::vector<RulesFile>& stack,
                       const std::filesystem::path& abs_path, bool is_dir);

// Determine if path is ignored by the cumulative rules on the stack.
// The stack must be ordered from higher-level directory to the current one.
bool is_ignored(const std::vector<RulesFile>& stack,
                const std::filesystem::path& abs_path, bool is_dir);

}  // namespace ignore

#endif
