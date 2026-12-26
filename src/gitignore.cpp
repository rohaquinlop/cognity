#include "../include/gitignore.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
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

bool match_class(std::string_view pattern, size_t start, size_t& next, char ch,
                 bool& matched) {
  size_t i = start + 1;
  bool negated = false;
  if (i < pattern.size() && (pattern[i] == '!' || pattern[i] == '^')) {
    negated = true;
    ++i;
  }
  bool hit = false;
  bool saw_char = false;
  while (i < pattern.size() && pattern[i] != ']') {
    auto read_char = [&](char& out) -> bool {
      if (i < pattern.size() && pattern[i] == '\\' && i + 1 < pattern.size()) {
        out = pattern[++i];
        ++i;
        return true;
      }
      out = pattern[i++];
      return true;
    };
    char lo = 0;
    read_char(lo);
    saw_char = true;
    if (i + 1 < pattern.size() && pattern[i] == '-' && pattern[i + 1] != ']') {
      ++i;
      char hi = 0;
      read_char(hi);
      if (ch >= lo && ch <= hi) hit = true;
    } else if (ch == lo) {
      hit = true;
    }
  }
  if (i >= pattern.size() || pattern[i] != ']') return false;
  next = i + 1;
  matched = saw_char && (hit != negated);
  return true;
}

bool glob_match_impl(const std::string& pattern, const std::string& text) {
  const size_t plen = pattern.size();
  const size_t tlen = text.size();
  std::vector<int8_t> memo((plen + 1) * (tlen + 1), -1);

  auto is_boundary = [&](size_t pos) {
    return (pos == 0 || pattern[pos - 1] == '/') &&
           (pos + 2 == plen || pattern[pos + 2] == '/');
  };

  auto solve = [&](auto&& self, size_t pi, size_t ti) -> bool {
    int8_t& cached = memo[pi * (tlen + 1) + ti];
    if (cached != -1) return cached != 0;

    bool result = false;
    if (pi == plen) {
      result = ti == tlen;
    } else if (pattern[pi] == '*' && pi + 1 < plen && pattern[pi + 1] == '*' &&
               is_boundary(pi)) {
      size_t end = pi;
      while (end < plen && pattern[end] == '*') ++end;
      if (end == plen) {
        result = true;
      } else {
        // "**/" matches zero or more path components.
        if (self(self, end + 1, ti)) {
          result = true;
        } else {
          for (size_t pos = ti; pos < tlen; ++pos) {
            if (text[pos] == '/' && self(self, pi, pos + 1)) {
              result = true;
              break;
            }
          }
        }
      }
    } else if (pattern[pi] == '*') {
      size_t end = ti;
      while (true) {
        if (self(self, pi + 1, end)) {
          result = true;
          break;
        }
        if (end >= tlen || text[end] == '/') break;
        ++end;
      }
    } else if (pattern[pi] == '?') {
      result = ti < tlen && text[ti] != '/' && self(self, pi + 1, ti + 1);
    } else if (pattern[pi] == '[') {
      size_t next = 0;
      bool class_matched = false;
      if (match_class(pattern, pi, next, ti < tlen ? text[ti] : '\0',
                      class_matched)) {
        if (ti < tlen && text[ti] != '/' && class_matched) {
          result = self(self, next, ti + 1);
        }
      } else {
        // Treat an unmatched '[' as a literal character.
        result = ti < tlen && text[ti] == '[' && self(self, pi + 1, ti + 1);
      }
    } else if (pattern[pi] == '\\' && pi + 1 < plen) {
      result =
        ti < tlen && text[ti] == pattern[pi + 1] && self(self, pi + 2, ti + 1);
    } else {
      result =
        ti < tlen && text[ti] == pattern[pi] && self(self, pi + 1, ti + 1);
    }
    cached = result ? 1 : 0;
    return result;
  };

  return solve(solve, 0, 0);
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

bool match_against(const ignore::Rule& r, const std::filesystem::path& base,
                   const std::filesystem::path& abs_path, bool is_dir) {
  if (r.dir_only && !is_dir) return false;

  std::error_code ec;
  auto rel = std::filesystem::relative(abs_path, base, ec);
  if (ec || rel.empty() || rel.is_absolute()) return false;
  auto first = rel.begin();
  if (first != rel.end() && *first == "..") return false;

  std::string rel_str = to_slash_path(rel);
  if (rel_str.starts_with("./")) rel_str = rel_str.substr(2);

  if (!r.has_slash && !r.anchored) {
    std::string name = abs_path.filename().generic_string();
    return ignore::glob_match(r.pattern, name);
  }

  return ignore::glob_match(r.pattern, rel_str);
}

}  // namespace

namespace ignore {

bool glob_match(const std::string& pattern, const std::string& text) {
  return glob_match_impl(pattern, text);
}

RulesFile load_rules_file(const std::filesystem::path& base,
                          const std::filesystem::path& file, RuleKind kind) {
  RulesFile rf;
  rf.base = base;
  rf.kind = kind;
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

MatchResult match_path(const std::vector<RulesFile>& stack,
                       const std::filesystem::path& abs_path, bool is_dir) {
  for (RuleKind kind :
       {RuleKind::Ignore, RuleKind::GitIgnore, RuleKind::Exclude}) {
    for (const auto& rf : std::views::reverse(stack)) {
      if (rf.kind != kind) continue;
      bool any = false;
      bool ignored = false;
      for (const auto& r : rf.rules) {
        if (match_against(r, rf.base, abs_path, is_dir)) {
          any = true;
          ignored = !r.negated;
        }
      }
      if (any) return ignored ? MatchResult::Ignored : MatchResult::Whitelisted;
    }
  }
  return MatchResult::None;
}

bool is_ignored(const std::vector<RulesFile>& stack,
                const std::filesystem::path& abs_path, bool is_dir) {
  return match_path(stack, abs_path, is_dir) == MatchResult::Ignored;
}

}  // namespace ignore
