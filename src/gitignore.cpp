#include "../include/gitignore.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::string to_slash_path(const std::filesystem::path& p) {
  return p.generic_string();
}

std::string trim_trailing_spaces(const std::string& raw) {
  std::string s = raw;
  if (!s.empty() && s.back() == '\r') s.pop_back();
  size_t end = s.size();
  while (end > 0 && s[end - 1] == ' ') {
    size_t backslashes = 0;
    for (size_t i = end - 1; i > 0 && s[i - 1] == '\\'; --i) ++backslashes;
    if (backslashes % 2 == 1) break;
    --end;
  }
  s.resize(end);
  return s;
}

struct ClassMatch {
  bool closed{false};
  bool matched{false};
  std::size_t next{0};
};

bool read_class_char(std::string_view pattern, std::size_t& i, char& out) {
  if (i < pattern.size() && pattern[i] == '\\' && i + 1 < pattern.size()) {
    out = pattern[++i];
    ++i;
    return true;
  }
  out = pattern[i++];
  return true;
}

bool class_atom_matches(std::string_view pattern, std::size_t& i, char ch) {
  char lo = 0;
  read_class_char(pattern, i, lo);
  if (!(i + 1 < pattern.size() && pattern[i] == '-' && pattern[i + 1] != ']'))
    return ch == lo;
  ++i;
  char hi = 0;
  read_class_char(pattern, i, hi);
  return ch >= lo && ch <= hi;
}

ClassMatch parse_match_class(std::string_view pattern, std::size_t start,
                             char ch) {
  std::size_t i = start + 1;
  bool negated = false;
  if (i < pattern.size() && (pattern[i] == '!' || pattern[i] == '^')) {
    negated = true;
    ++i;
  }
  bool hit = false;
  bool saw_char = false;
  while (i < pattern.size() && pattern[i] != ']') {
    saw_char = true;
    if (class_atom_matches(pattern, i, ch)) hit = true;
  }
  if (i >= pattern.size() || pattern[i] != ']') return {};
  return ClassMatch{
    .closed = true, .matched = saw_char && (hit != negated), .next = i + 1};
}

class GlobMatcher {
 public:
  GlobMatcher(const std::string& pattern, const std::string& text)
      : pattern_(pattern),
        text_(text),
        memo_((pattern.size() + 1) * (text.size() + 1), -1) {}

  bool solve(std::size_t pi, std::size_t ti) {
    int8_t& cached = memo_[pi * (text_.size() + 1) + ti];
    if (cached != -1) return cached != 0;
    const bool result = compute(pi, ti);
    cached = result ? 1 : 0;
    return result;
  }

 private:
  [[nodiscard]] bool is_boundary(std::size_t pos) const {
    return (pos == 0 || pattern_[pos - 1] == '/') &&
           (pos + 2 == pattern_.size() || pattern_[pos + 2] == '/');
  }

  [[nodiscard]] bool is_double_star(std::size_t pi) const {
    return pattern_[pi] == '*' && pi + 1 < pattern_.size() &&
           pattern_[pi + 1] == '*' && is_boundary(pi);
  }

  bool compute(std::size_t pi, std::size_t ti) {
    if (pi == pattern_.size()) return ti == text_.size();
    const char c = pattern_[pi];
    if (is_double_star(pi)) return match_double_star(pi, ti);
    if (c == '*') return match_single_star(pi, ti);
    if (c == '?') return match_question(pi, ti);
    if (c == '[') return match_bracket(pi, ti);
    if (c == '\\' && pi + 1 < pattern_.size()) return match_escape(pi, ti);
    return match_literal(pi, ti);
  }

  bool match_double_star(std::size_t pi, std::size_t ti) {
    std::size_t end = pi;
    while (end < pattern_.size() && pattern_[end] == '*') ++end;
    if (end == pattern_.size()) return true;
    if (solve(end + 1, ti)) return true;
    for (std::size_t pos = ti; pos < text_.size(); ++pos) {
      if (text_[pos] == '/' && solve(pi, pos + 1)) return true;
    }
    return false;
  }

  bool match_single_star(std::size_t pi, std::size_t ti) {
    std::size_t end = ti;
    while (true) {
      if (solve(pi + 1, end)) return true;
      if (end >= text_.size() || text_[end] == '/') return false;
      ++end;
    }
  }

  bool match_question(std::size_t pi, std::size_t ti) {
    return ti < text_.size() && text_[ti] != '/' && solve(pi + 1, ti + 1);
  }

  bool match_bracket(std::size_t pi, std::size_t ti) {
    const char ch = ti < text_.size() ? text_[ti] : '\0';
    const ClassMatch match = parse_match_class(pattern_, pi, ch);
    if (match.closed) {
      if (ti < text_.size() && text_[ti] != '/' && match.matched)
        return solve(match.next, ti + 1);
      return false;
    }
    // Treat an unmatched '[' as a literal character.
    return ti < text_.size() && text_[ti] == '[' && solve(pi + 1, ti + 1);
  }

  bool match_escape(std::size_t pi, std::size_t ti) {
    return ti < text_.size() && text_[ti] == pattern_[pi + 1] &&
           solve(pi + 2, ti + 1);
  }

  bool match_literal(std::size_t pi, std::size_t ti) {
    return ti < text_.size() && text_[ti] == pattern_[pi] &&
           solve(pi + 1, ti + 1);
  }

  const std::string& pattern_;
  const std::string& text_;
  std::vector<int8_t> memo_;
};

bool glob_match_impl(const std::string& pattern, const std::string& text) {
  GlobMatcher matcher(pattern, text);
  return matcher.solve(0, 0);
}

bool parse_rule_line(const std::string& raw, ignore::Rule& out) {
  std::string s = trim_trailing_spaces(raw);
  if (s.empty()) return false;
  if (s[0] == '#') return false;

  ignore::Rule r;
  size_t pos = 0;
  if (s[pos] == '!') {
    r.negated = true;
    ++pos;
  }
  std::string pat = s.substr(pos);
  if (pat.empty()) return false;

  if (pat.back() == '/') {
    r.dir_only = true;
    pat.pop_back();
  }
  if (!pat.empty() && pat.front() == '/') {
    r.anchored = true;
    pat.erase(pat.begin());
  }
  r.has_slash = pat.find('/') != std::string::npos;
  r.pattern = pat;
  out = r;
  return !r.pattern.empty();
}

struct RelativePath {
  bool valid{false};
  std::string text;
};

RelativePath relative_to_base(const std::filesystem::path& canonical_abs,
                              const std::filesystem::path& canonical_base) {
  RelativePath out;
  if (canonical_abs.empty() || canonical_base.empty()) return out;
  const std::filesystem::path rel =
    canonical_abs.lexically_relative(canonical_base);
  if (rel.empty() || rel.is_absolute()) return out;
  auto first = rel.begin();
  if (first != rel.end() && *first == "..") return out;
  out.valid = true;
  out.text = to_slash_path(rel);
  if (out.text.starts_with("./")) out.text = out.text.substr(2);
  return out;
}

bool pattern_matches(const ignore::Rule& r, const std::string& name,
                     const RelativePath& rel, bool is_dir) {
  if (r.dir_only && !is_dir) return false;
  if (!rel.valid) return false;
  if (!r.has_slash && !r.anchored) return ignore::glob_match(r.pattern, name);
  return ignore::glob_match(r.pattern, rel.text);
}

std::optional<ignore::MatchResult> match_rules_file(
  const ignore::RulesFile& rf, const std::filesystem::path& canonical_abs,
  const std::string& name, bool is_dir) {
  bool any = false;
  bool ignored = false;
  const RelativePath rel = relative_to_base(canonical_abs, rf.canonical_base);
  for (const auto& r : rf.rules) {
    if (!pattern_matches(r, name, rel, is_dir)) continue;
    any = true;
    ignored = !r.negated;
  }
  if (!any) return std::nullopt;
  return ignored ? ignore::MatchResult::Ignored
                 : ignore::MatchResult::Whitelisted;
}

}  // namespace

namespace ignore {

bool glob_match(const std::string& pattern, const std::string& text) {
  return glob_match_impl(pattern, text);
}

RulesFile load_rules_file(const std::filesystem::path& base,
                          const std::filesystem::path& file, RuleKind kind) {
  RulesFile rf;
  rf.kind = kind;
  std::error_code ec;
  std::filesystem::path canonical = std::filesystem::weakly_canonical(base, ec);
  if (!ec) rf.canonical_base = std::move(canonical);
  std::ifstream in(file);
  if (!in.good()) return rf;
  std::string line;
  while (std::getline(in, line)) {
    Rule r;
    if (parse_rule_line(line, r)) rf.rules.push_back(std::move(r));
  }
  return rf;
}

std::vector<RulesFile> load_rules_for_dir_all(
  const std::filesystem::path& dir) {
  std::vector<RulesFile> files;
  auto ignore_file = load_rules_file(dir, dir / ".ignore", RuleKind::Ignore);
  if (!ignore_file.rules.empty()) files.push_back(std::move(ignore_file));
  auto gitignore =
    load_rules_file(dir, dir / ".gitignore", RuleKind::GitIgnore);
  if (!gitignore.rules.empty()) files.push_back(std::move(gitignore));
  return files;
}

RulesFile load_rules_for_dir(const std::filesystem::path& dir) {
  return load_rules_file(dir, dir / ".gitignore", RuleKind::GitIgnore);
}

// Resolves abs_path once; an invalid resolution or an empty rule base matches
// nothing.
MatchResult match_path(const std::vector<RulesFile>& stack,
                       const std::filesystem::path& abs_path, bool is_dir) {
  if (stack.empty()) return MatchResult::None;
  std::error_code ec;
  std::filesystem::path canonical_abs =
    std::filesystem::weakly_canonical(abs_path, ec);
  if (ec) canonical_abs.clear();
  const std::string name = abs_path.filename().generic_string();
  for (RuleKind kind :
       {RuleKind::Ignore, RuleKind::GitIgnore, RuleKind::Exclude}) {
    for (const auto& rf : std::views::reverse(stack)) {
      if (rf.kind != kind) continue;
      const auto result = match_rules_file(rf, canonical_abs, name, is_dir);
      if (result.has_value()) return *result;
    }
  }
  return MatchResult::None;
}

bool is_ignored(const std::vector<RulesFile>& stack,
                const std::filesystem::path& abs_path, bool is_dir) {
  return match_path(stack, abs_path, is_dir) == MatchResult::Ignored;
}

}  // namespace ignore
