#pragma once

#include <tree_sitter/api.h>

#ifdef __linux__
#include <cstring>
#endif

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <ranges>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "./gitignore.h"
#include "./gsg.h"
#include "./languages.h"

struct SourcingReport {
  std::vector<std::string> ignored_files;
  std::vector<std::string> missing_inputs;
  bool excluded_explicit_file{false};
  bool excluded_explicit_python{false};
};

void collect_source_files(const std::vector<std::string>& inputs,
                          const std::vector<Language>& filter,
                          const std::vector<std::string>& excludes,
                          std::vector<std::string>& out,
                          bool force_exclude = false,
                          SourcingReport* report = nullptr,
                          bool collect_ignored_files = false);

// Inputs without explicit file arguments matched by excludes, relative to
// invocation_path. Directory arguments stay because their walk applies the
// patterns itself.
std::vector<std::string> without_excluded_explicit_files(
  const std::vector<std::string>& inputs,
  const std::vector<std::string>& excludes,
  const std::string& invocation_path = ".");

namespace sourcing {

namespace detail {

using Path = std::filesystem::path;

[[nodiscard]] inline bool language_is_selected(
  Language lang, const std::vector<Language>& filter) {
  if (filter.empty()) return true;
  for (auto l : filter)
    if (l == lang) return true;
  return false;
}

[[nodiscard]] inline Path canonical_path(const Path& p) {
  std::error_code ec;
  auto c = std::filesystem::canonical(p, ec);
  if (!ec) return c;
  c = std::filesystem::weakly_canonical(p, ec);
  if (!ec) return c;
  c = std::filesystem::absolute(p, ec);
  if (!ec) return c.lexically_normal();
  return p.lexically_normal();
}

[[nodiscard]] inline std::string canonical_key(const Path& p) {
  return canonical_path(p).generic_string();
}

inline std::string read_first_line(const Path& p) {
  std::ifstream in(p);
  if (!in.good()) return {};
  std::string line;
  std::getline(in, line);
  if (!line.empty() && line.back() == '\r') line.pop_back();
  return line;
}

inline Path git_exclude_file(const Path& repo_dir) {
  Path dot_git = repo_dir / ".git";
  std::error_code ec;
  if (std::filesystem::is_directory(dot_git, ec)) {
    return dot_git / "info" / "exclude";
  }
  if (!std::filesystem::is_regular_file(dot_git, ec)) return {};
  std::string first = read_first_line(dot_git);
  const std::string prefix = "gitdir: ";
  if (!first.starts_with(prefix)) return {};
  Path git_dir = Path(first.substr(prefix.size()));
  if (git_dir.is_relative()) git_dir = repo_dir / git_dir;
  git_dir = canonical_path(git_dir);
  Path common_dir = git_dir;
  if (std::filesystem::is_regular_file(git_dir / "commondir", ec)) {
    std::string common = read_first_line(git_dir / "commondir");
    if (!common.empty()) {
      Path common_path(common);
      if (common_path.is_relative()) common_path = git_dir / common_path;
      common_dir = canonical_path(common_path);
    }
  }
  return common_dir / "info" / "exclude";
}

inline void push_dir_rules(const Path& dir_abs,
                           std::vector<ignore::RulesFile>& stack) {
  auto files = ignore::load_rules_for_dir_all(dir_abs);
  for (auto& rf : files) stack.push_back(std::move(rf));

  std::error_code ec;
  Path dot_git = dir_abs / ".git";
  if (std::filesystem::exists(dot_git, ec)) {
    Path exclude = git_exclude_file(dir_abs);
    if (!exclude.empty()) {
      auto rf =
        ignore::load_rules_file(dir_abs, exclude, ignore::RuleKind::Exclude);
      if (!rf.rules.empty()) stack.push_back(std::move(rf));
    }
  }
}

inline std::vector<Path> ancestor_dirs(const Path& root_abs) {
  std::vector<Path> dirs;
  Path cur = root_abs.parent_path();
  while (!cur.empty()) {
    dirs.push_back(cur);
    Path parent = cur.parent_path();
    if (parent == cur) break;
    cur = parent;
  }
  std::ranges::reverse(dirs);
  return dirs;
}

[[nodiscard]] inline bool is_hidden_name(const Path& p) {
  std::string name = p.filename().string();
  return !name.empty() && name.front() == '.';
}

inline void expand_braces(const std::string& pattern,
                          std::vector<std::string>& out, int depth) {
  constexpr size_t kMaxExpansions = 1024;
  if (out.size() >= kMaxExpansions || depth > 32) return;
  size_t open = pattern.find('{');
  if (open == std::string::npos) {
    out.push_back(pattern);
    return;
  }
  int level = 0;
  size_t close = std::string::npos;
  std::vector<size_t> commas;
  for (size_t i = open; i < pattern.size(); ++i) {
    if (pattern[i] == '{') {
      ++level;
    } else if (pattern[i] == '}') {
      --level;
      if (level == 0) {
        close = i;
        break;
      }
    } else if (pattern[i] == ',' && level == 1) {
      commas.push_back(i);
    }
  }
  if (close == std::string::npos || commas.empty()) {
    out.push_back(pattern);
    return;
  }
  std::string prefix = pattern.substr(0, open);
  std::string suffix = pattern.substr(close + 1);
  auto append_alt = [&](size_t start, size_t end) {
    std::string combined = prefix;
    combined.append(pattern, start, end - start);
    combined += suffix;
    expand_braces(combined, out, depth + 1);
  };
  size_t start = open + 1;
  for (size_t comma : commas) {
    append_alt(start, comma);
    start = comma + 1;
    if (out.size() >= kMaxExpansions) return;
  }
  append_alt(start, close);
}

[[nodiscard]] inline bool unmatchable_pattern(const std::string& p) {
  if (p.empty() || p.front() == '/' || p.back() == '/') return true;
  if (p == "." || p.starts_with("./") || p.starts_with("../")) return true;
  if (p.size() >= 2 && std::isalpha(static_cast<unsigned char>(p[0])) &&
      p[1] == ':')
    return true;
  return false;
}

class ExcludeMatcher {
 public:
  explicit ExcludeMatcher(const std::vector<std::string>& patterns) {
    for (const auto& raw : patterns) {
      std::string p = raw;
      std::ranges::replace(p, '\\', '/');
      if (unmatchable_pattern(p)) continue;
      expand_braces(p, patterns_, 0);
    }
  }

  [[nodiscard]] bool matches(const Path& abs, const Path& root_abs) const {
    if (patterns_.empty()) return false;
    return matches_inside(abs, root_abs);
  }

 private:
  [[nodiscard]] bool matches_inside(const Path& abs, const Path& base) const {
    Path rel = abs.lexically_relative(base);
    if (rel.empty() || rel == "." || rel.is_absolute()) return false;
    auto first = rel.begin();
    if (first != rel.end() && *first == "..") return false;
    std::string rel_str = rel.generic_string();
    if (rel_str.starts_with("./")) rel_str = rel_str.substr(2);
    for (const auto& pattern : patterns_) {
      if (ignore::glob_match(pattern, rel_str)) return true;
    }
    return false;
  }

  std::vector<std::string> patterns_;
};

struct Discovered {
  std::string display;
  std::string key;
};

inline bool is_reportable_source(const Path& p,
                                 const std::vector<Language>& filter) {
  Language lang = language_from_path(p.string());
  return lang != Language::Unknown && language_is_selected(lang, filter);
}

inline void collect_dir(const Path& dir_display, const Path& dir_abs,
                        const Path& root_abs,
                        const std::vector<Language>& filter,
                        const ExcludeMatcher& excludes,
                        std::vector<Discovered>& out,
                        std::vector<ignore::RulesFile>& stack,
                        bool force_exclude, SourcingReport* report,
                        bool inside_ignored, bool collect_ignored_files) {
  (void)force_exclude;
  size_t stack_size = stack.size();
  push_dir_rules(dir_abs, stack);

  std::error_code ec;
  for (std::filesystem::directory_iterator it(dir_display, ec), end; it != end;
       it.increment(ec)) {
    if (ec) break;
    const std::filesystem::directory_entry& ent = *it;
    const Path& p = ent.path();
    Path child_abs = dir_abs / p.filename();

    std::error_code type_ec;
    bool is_dir = ent.is_directory(type_ec);
    if (type_ec) is_dir = false;
    bool is_reg = ent.is_regular_file(type_ec);
    if (type_ec) is_reg = false;

    const bool hidden = is_hidden_name(p);
    const auto ignored = hidden ? ignore::MatchResult::Ignored
                                : ignore::match_path(stack, child_abs, is_dir);
    const bool excluded = excludes.matches(child_abs, root_abs);

    if (inside_ignored || hidden || ignored == ignore::MatchResult::Ignored) {
      if (collect_ignored_files && report != nullptr && !excluded) {
        if (is_dir) {
          collect_dir(p, child_abs, root_abs, filter, excludes, out, stack,
                      force_exclude, report, true, collect_ignored_files);
        } else if (is_reg && is_reportable_source(p, filter)) {
          report->ignored_files.push_back(p.string());
        }
      }
      continue;
    }

    if (excluded) continue;

    if (is_dir) {
      collect_dir(p, child_abs, root_abs, filter, excludes, out, stack,
                  force_exclude, report, false, collect_ignored_files);
      continue;
    }
    if (!is_reg) continue;

    std::string fpath = p.string();
    Language lang = language_from_path(fpath);
    if (lang == Language::Unknown) continue;
    if (!language_is_selected(lang, filter)) continue;
    out.push_back(
      Discovered{.display = fpath, .key = canonical_key(child_abs)});
  }

  stack.resize(stack_size);
}

}  // namespace detail

inline void collect_source_files_impl(const std::vector<std::string>& inputs,
                                      const std::vector<Language>& filter,
                                      const std::vector<std::string>& excludes,
                                      std::vector<std::string>& out,
                                      bool force_exclude = false,
                                      SourcingReport* report = nullptr,
                                      bool collect_ignored_files = false) {
  using namespace detail;
  ExcludeMatcher exclude_matcher(excludes);
  std::unordered_set<std::string> seen;

  for (const auto& input : inputs) {
    Path path(input);
    std::error_code exists_ec;
    if (!std::filesystem::exists(path, exists_ec)) {
      if (report != nullptr) report->missing_inputs.push_back(input);
      continue;
    }
    std::error_code ec;
    if (std::filesystem::is_directory(path, ec)) {
      std::error_code iter_ec;
      std::filesystem::directory_iterator probe(path, iter_ec);
      if (iter_ec) {
        if (report != nullptr) report->missing_inputs.push_back(input);
        continue;
      }
      Path root_abs = canonical_path(path);
      std::vector<ignore::RulesFile> stack;
      for (const auto& dir : ancestor_dirs(root_abs))
        push_dir_rules(dir, stack);

      std::vector<Discovered> local;
      collect_dir(path, root_abs, root_abs, filter, exclude_matcher, local,
                  stack, force_exclude, report, false, collect_ignored_files);
      std::ranges::sort(local, [](const Discovered& a, const Discovered& b) {
        if (a.key != b.key) return a.key < b.key;
        return a.display < b.display;
      });
      for (const auto& d : local) {
        if (seen.insert(d.key).second) out.push_back(d.display);
      }
    } else if (std::filesystem::is_regular_file(path, ec)) {
      std::string fpath = path.string();
      Language lang = language_from_path(fpath);
      if (lang == Language::Unknown) continue;
      if (!language_is_selected(lang, filter)) continue;
      if (force_exclude) {
        std::error_code root_ec;
        Path root_abs = canonical_path(std::filesystem::current_path(root_ec));
        if (!root_ec &&
            exclude_matcher.matches(canonical_path(path), root_abs)) {
          if (report != nullptr) {
            report->excluded_explicit_file = true;
            if (lang == Language::Python)
              report->excluded_explicit_python = true;
          }
          continue;
        }
      }
      std::string key = canonical_key(path);
      if (seen.insert(key).second) out.push_back(fpath);
    } else if (report != nullptr) {
      report->missing_inputs.push_back(input);
    }
  }
}

}  // namespace sourcing
