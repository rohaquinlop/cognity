#ifndef DIFF_INTERNAL_H
#define DIFF_INTERNAL_H

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "./cognitive_complexity.h"
#include "./diff.h"
#include "./ignore_stack_cache.h"
#include "./languages.h"

namespace diff_detail {

namespace fs = std::filesystem;

enum class UnresolvedKind : std::uint8_t {
  Outside,
  UnknownRef,
  NotPinned,
  PinnedCommitMissing,
};

inline constexpr auto kGitTimeout = std::chrono::seconds(15);
inline constexpr auto kGitRootTimeout = std::chrono::seconds(10);
inline constexpr std::size_t kMaxProcessOutputBytes =
  static_cast<std::size_t>(32) * 1024u * 1024u;
inline constexpr std::size_t kMaxErrorOutputBytes =
  static_cast<std::size_t>(1024) * 1024u;
inline constexpr std::size_t kMaxBlobBytes =
  static_cast<std::size_t>(32) * 1024u * 1024u;

inline std::string to_slashes(std::string value) {
  std::ranges::replace(value, '\\', '/');
  return value;
}

inline std::string slashed(const fs::path& path) {
  return to_slashes(path.generic_string());
}

inline std::string path_argument(const fs::path& path) {
#ifdef _WIN32
  const auto text = path.u8string();
  return std::string(reinterpret_cast<const char*>(text.data()), text.size());
#else
  return path.string();
#endif
}

inline std::string trim_value(std::string value) {
  while (!value.empty() && (value.back() == '\n' || value.back() == '\r' ||
                            value.back() == ' ' || value.back() == '\t'))
    value.pop_back();
  return value;
}

struct ProcessOutput {
  bool started{false};
  bool success{false};
  bool timed_out{false};
  bool output_too_large{false};
  std::string output;
  std::string error_output;
};

ProcessOutput run_process(const std::string& program,
                          const std::vector<std::string>& args,
                          std::chrono::milliseconds timeout = kGitTimeout,
                          std::size_t max_output = kMaxProcessOutputBytes);
ProcessOutput run_git(const fs::path& root,
                      const std::vector<std::string>& args,
                      std::chrono::milliseconds timeout = kGitTimeout);
ProcessOutput run_git_in(const fs::path& directory,
                         const std::vector<std::string>& args,
                         std::chrono::milliseconds timeout = kGitTimeout);

std::optional<fs::path> git_root(const fs::path& directory);
std::optional<std::string> commit_id(const fs::path& root,
                                     const std::string& ref);
std::optional<std::string> pinned_commit(const std::string& commit,
                                         const std::string& path,
                                         const fs::path& root);
std::optional<std::string> git_blob(const fs::path& root,
                                    const std::string& spec);

inline bool path_contains(const fs::path& root, const fs::path& candidate) {
  auto root_it = root.begin();
  auto candidate_it = candidate.begin();
  for (; root_it != root.end(); ++root_it, ++candidate_it) {
    if (candidate_it == candidate.end() || *root_it != *candidate_it)
      return false;
  }
  return true;
}

inline bool selected_language(const std::string& path,
                              const std::vector<Language>& filter) {
  const Language lang = language_from_path(path);
  if (lang == Language::Unknown) return false;
  if (filter.empty()) return true;
  return std::ranges::find(filter, lang) != filter.end();
}

inline fs::path canonical_or_lexical(const fs::path& path) {
  std::error_code ec;
  fs::path resolved = fs::weakly_canonical(path, ec);
  if (ec) resolved = fs::absolute(path, ec);
  if (ec) resolved = path;
  return resolved.lexically_normal();
}

inline fs::path resolve_argument(const std::string& raw,
                                 const fs::path& invocation) {
  fs::path path(raw);
  if (path.is_relative()) path = invocation / path;
  std::error_code ec;
  if (fs::exists(path, ec) && !ec) {
    fs::path resolved = fs::canonical(path, ec);
    if (!ec) return resolved;
  }
  fs::path parent = path.parent_path();
  if (parent.empty()) parent = invocation;
  std::error_code parent_ec;
  fs::path canonical_parent = fs::canonical(parent, parent_ec);
  if (parent_ec) canonical_parent = std::move(parent);
  if (!path.filename().empty())
    return (canonical_parent / path.filename()).lexically_normal();
  return canonical_parent.lexically_normal();
}

inline std::vector<std::string> split_csv_value(const std::string& value) {
  std::vector<std::string> out;
  std::size_t start = 0;
  while (start <= value.size()) {
    const std::size_t comma = value.find(',', start);
    std::string token = value.substr(
      start, comma == std::string::npos ? std::string::npos : comma - start);
    while (!token.empty() && (token.front() == ' ' || token.front() == '\t'))
      token.erase(token.begin());
    while (!token.empty() && (token.back() == ' ' || token.back() == '\t'))
      token.pop_back();
    if (!token.empty()) out.push_back(std::move(token));
    if (comma == std::string::npos) break;
    start = comma + 1;
  }
  return out;
}

inline bool directory_relative_path(const fs::path& directory,
                                    const fs::path& file, fs::path& relative) {
  relative = file.lexically_relative(directory);
  if (relative.empty() || relative.is_absolute()) return false;
  auto first = relative.begin();
  return first == relative.end() || *first != "..";
}

inline bool has_hidden_component(const fs::path& relative) {
  for (const auto& component : relative) {
    const std::string name = component.string();
    if (!name.empty() && name.front() == '.') return true;
  }
  return false;
}

class Coverage {
  struct Entry {
    fs::path path;
    bool directory{false};
  };

 public:
  Coverage(const std::vector<std::string>& paths,
           const std::vector<std::string>& excludes,
           const std::vector<Language>& languages,
           const std::string& invocation_path)
      : languages_(languages) {
    invocation_ = canonical_or_lexical(fs::path(invocation_path));
    for (const auto& raw : paths) {
      fs::path path(raw);
      if (path.is_relative()) path = fs::path(invocation_path) / path;
      std::error_code ec;
      bool is_dir = fs::is_directory(path, ec) && !ec;
      Entry entry{.path = resolve_argument(raw, invocation_),
                  .directory = is_dir};
      entries_.push_back(std::move(entry));
    }
    for (const auto& raw : excludes) {
      for (auto& token : split_csv_value(raw)) {
        std::ranges::replace(token, '\\', '/');
        if (token.empty() || token.front() == '/' || token.back() == '/' ||
            token == "." || token.starts_with("./") || token.starts_with("../"))
          continue;
        excludes_.push_back(std::move(token));
      }
    }
  }

  [[nodiscard]] bool covers(const fs::path& file_path) const {
    const fs::path file = canonical_or_lexical(file_path);
    const std::string file_text = slashed(file);
    if (language_from_path(file_text) == Language::Unknown) return false;
    if (!selected_language(file_text, languages_)) return false;
    for (const auto& entry : entries_) {
      if (!entry.directory) {
        if (entry.path == file) return true;
        continue;
      }
      if (directory_entry_covers(entry, file)) return true;
    }
    return false;
  }

 private:
  [[nodiscard]] std::string relative_to_invocation(const fs::path& file) const {
    const fs::path rel = file.lexically_relative(invocation_);
    if (rel.empty() || rel.is_absolute()) return slashed(file);
    auto first = rel.begin();
    if (first != rel.end() && *first == "..") return slashed(file);
    return slashed(rel);
  }

  [[nodiscard]] bool excluded(const std::string& relative) const {
    for (const auto& pattern : excludes_)
      if (ignore::glob_match(pattern, relative)) return true;
    return false;
  }

  static void push_rules(const fs::path& directory,
                         std::vector<ignore::RulesFile>& stack) {
    auto files = ignore::load_rules_for_dir_all(directory);
    for (auto& rules : files) stack.push_back(std::move(rules));
    std::error_code ec;
    const fs::path dot_git = directory / ".git";
    if (fs::is_directory(dot_git, ec) && !ec) {
      const fs::path exclude = dot_git / "info" / "exclude";
      auto rules =
        ignore::load_rules_file(directory, exclude, ignore::RuleKind::Exclude);
      if (!rules.rules.empty()) stack.push_back(std::move(rules));
    }
  }

  [[nodiscard]] bool directory_entry_covers(const Entry& entry,
                                            const fs::path& file) const {
    fs::path relative;
    if (!directory_relative_path(entry.path, file, relative)) return false;
    if (has_hidden_component(relative)) return false;
    const std::string rel_text = slashed(relative);
    if (excluded(rel_text) || excluded(relative_to_invocation(file)))
      return false;
    return !ignore_rules_hide(entry.path, file);
  }

  static std::vector<fs::path> ancestor_directories(const fs::path& directory) {
    std::vector<fs::path> ancestors;
    for (fs::path cur = directory.parent_path(); !cur.empty();
         cur = cur.parent_path()) {
      ancestors.push_back(cur);
      if (cur == cur.root_path()) break;
      if (cur.parent_path() == cur) break;
    }
    std::ranges::reverse(ancestors);
    return ancestors;
  }

  static std::vector<ignore::RulesFile> build_ignore_stack(
    const fs::path& directory, const fs::path& relative_parent) {
    std::vector<ignore::RulesFile> stack;
    const auto ancestors = ancestor_directories(directory);
    for (const auto& ancestor : ancestors) push_rules(ancestor, stack);
    push_rules(directory, stack);
    fs::path current = directory;
    for (const auto& part : relative_parent) {
      current /= part;
      std::error_code ec;
      if (fs::is_directory(current, ec) && !ec) push_rules(current, stack);
    }
    return stack;
  }

  static bool relative_hits_ignored(
    const fs::path& directory, const fs::path& relative,
    const std::vector<ignore::RulesFile>& stack) {
    fs::path current = directory;
    for (auto it = relative.begin(); it != relative.end(); ++it) {
      current /= *it;
      auto next = it;
      ++next;
      const bool is_dir = next != relative.end();
      if (ignore::match_path(stack, current, is_dir) ==
          ignore::MatchResult::Ignored)
        return true;
    }
    return false;
  }

  [[nodiscard]] bool ignore_rules_hide(const fs::path& directory,
                                       const fs::path& file) const {
    const fs::path relative = file.lexically_relative(directory);
    if (relative.empty() || relative.is_absolute()) return false;
    const fs::path parent = relative.parent_path();
    return relative_hits_ignored(directory, relative,
                                 ignore_stack_cache_.get(directory, parent));
  }

  fs::path invocation_;
  std::vector<Entry> entries_;
  std::vector<std::string> excludes_;
  IgnoreStackCache ignore_stack_cache_{build_ignore_stack};
  std::vector<Language> languages_;
};

struct Change {
  std::optional<std::string> old_path;
  std::optional<std::string> new_path;
  bool old_regular{false};
  bool new_regular{false};
};

std::vector<Change> changed_files(const std::string& ref, const fs::path& root,
                                  bool staged, bool& ok);

struct Unresolved {
  std::string file_path;
  UnresolvedKind kind{UnresolvedKind::Outside};
  std::string repository;
  std::string commit;
};

struct CommitResolution {
  bool ok{false};
  std::string commit;
  UnresolvedKind kind{UnresolvedKind::UnknownRef};
  std::string repository;
  std::string missing_commit;
};

inline std::optional<fs::path> find_nearest_git_dir(const fs::path& directory) {
  for (fs::path current = directory;;) {
    std::error_code ec;
    if (fs::exists(current / ".git", ec) && !ec) return current;
    const fs::path parent = current.parent_path();
    if (parent.empty() || parent == current) return std::nullopt;
    current = parent;
  }
}

inline std::optional<fs::path> query_git_root(const fs::path& directory) {
  const auto out =
    run_git_in(directory, {"rev-parse", "--show-toplevel"}, kGitRootTimeout);
  if (!out.started || !out.success) return std::nullopt;
  const std::string value = trim_value(out.output);
  if (value.empty()) return std::nullopt;
  std::error_code ec;
  fs::path resolved = fs::canonical(fs::path(value), ec);
  if (ec) resolved = fs::path(value);
  return resolved;
}

class RepositoryLocator {
 public:
  RepositoryLocator(fs::path invocation, std::string git_ref)
      : invocation_(std::move(invocation)), git_ref_(std::move(git_ref)) {}

  struct Location {
    bool ok{false};
    fs::path root;
    std::string commit;
    UnresolvedKind kind{UnresolvedKind::Outside};
    std::string repository;
    std::string missing_commit;
  };

  Location locate(const fs::path& file) {
    fs::path directory = file.parent_path();
    if (directory.empty()) directory = invocation_;
    const auto root = root_of(directory);
    if (!root.has_value()) {
      Location location;
      location.kind = UnresolvedKind::Outside;
      return location;
    }
    const CommitResolution resolved = commit_of(*root);
    Location location;
    location.root = *root;
    if (!resolved.ok) {
      location.kind = resolved.kind;
      location.repository = resolved.repository;
      location.missing_commit = resolved.missing_commit;
      return location;
    }
    location.ok = true;
    location.commit = resolved.commit;
    return location;
  }

 private:
  std::optional<fs::path> root_of(const fs::path& directory) {
    const auto nearest = find_nearest_git_dir(directory);
    if (!nearest.has_value()) return std::nullopt;
    const std::string key = nearest->string();
    auto cached = roots_.find(key);
    if (cached != roots_.end()) return cached->second;
    const auto root = query_git_root(*nearest);
    roots_[key] = root;
    return root;
  }

  CommitResolution commit_of(const fs::path& root) {
    const std::string key = root.string();
    auto cached = commits_.find(key);
    if (cached != commits_.end()) return cached->second;
    const CommitResolution resolved = resolve_commit(root);
    commits_[key] = resolved;
    return resolved;
  }

  CommitResolution resolve_commit(const fs::path& root) {
    std::string repository = root.string();
    const auto outer = enclosing_outer(root);
    if (!outer.has_value()) {
      if (auto commit = commit_id(root, git_ref_); commit.has_value()) {
        CommitResolution result;
        result.ok = true;
        result.commit = std::move(*commit);
        return result;
      }
      CommitResolution result;
      result.kind = UnresolvedKind::UnknownRef;
      result.repository = std::move(repository);
      return result;
    }
    CommitResolution outer_commit = commit_of(outer->first);
    if (!outer_commit.ok) return outer_commit;
    const auto pinned =
      pinned_commit(outer_commit.commit, outer->second, outer->first);
    if (!pinned.has_value()) {
      CommitResolution result;
      result.kind = UnresolvedKind::NotPinned;
      result.repository = std::move(repository);
      return result;
    }
    if (auto commit = commit_id(root, *pinned); commit.has_value()) {
      CommitResolution result;
      result.ok = true;
      result.commit = std::move(*commit);
      return result;
    }
    CommitResolution result;
    result.kind = UnresolvedKind::PinnedCommitMissing;
    result.repository = std::move(repository);
    result.missing_commit = *pinned;
    return result;
  }

  std::optional<std::pair<fs::path, std::string>> enclosing_outer(
    const fs::path& root) {
    if (path_contains(root, invocation_)) return std::nullopt;
    const fs::path parent = root.parent_path();
    if (parent.empty() || parent == root) return std::nullopt;
    const auto outer = root_of(parent);
    if (!outer.has_value() || *outer == root || !path_contains(*outer, parent))
      return std::nullopt;
    const fs::path relative = root.lexically_relative(*outer);
    if (relative.empty() || relative.is_absolute()) return std::nullopt;
    auto first = relative.begin();
    if (first != relative.end() && *first == "..") return std::nullopt;
    return std::make_pair(*outer, to_slashes(relative.generic_string()));
  }

  fs::path invocation_;
  std::string git_ref_;
  std::map<std::string, std::optional<fs::path>> roots_;
  std::map<std::string, CommitResolution> commits_;
};

struct ComparedFile {
  int repo_id{-1};
  std::string display_path;
  std::string old_path_for_language;
  std::string new_path_for_language;
  std::string old_path_from_root;
  std::optional<std::string> old_content;
  std::optional<std::string> new_content;
  std::vector<FunctionComplexity> old_visible;
  std::vector<FunctionComplexity> new_visible;
  std::vector<IgnoredByChange> ignored;
  std::size_t entry_start{0};
  std::size_t entry_end{0};
};

struct BodyData {
  std::vector<std::optional<std::string>> entry_bodies;
  std::map<std::string, std::pair<std::size_t, std::size_t>> counts;
};

void append_entries_for_file(
  DiffReport& report, ComparedFile& compared,
  const std::map<std::string, unsigned int>& old_map,
  const std::map<std::string, unsigned int>& current_map);
std::vector<IgnoredByChange> compute_ignored_by_change(
  const std::string& display_path,
  const std::optional<std::string>& old_content,
  const std::optional<std::string>& new_content, Language lang,
  const std::string& language_path);
BodyData compute_bodies(const std::vector<ComparedFile>& compared_files,
                        const std::vector<DiffEntry>& entries,
                        unsigned int max_complexity_allowed);
std::optional<std::map<std::string, unsigned int>> unmarked_map_for(
  const std::optional<std::string>& new_content, Language lang,
  const std::string& path);
void drop_marked_for_content(
  std::map<std::string, unsigned int>& old_map,
  const std::map<std::string, unsigned int>& current_map,
  const std::optional<std::string>& new_content, Language lang,
  const std::string& path);
void analyze_old_visible(ComparedFile& compared);
void analyze_new_visible(ComparedFile& compared);
std::map<std::string, unsigned int> keyed_complexities(
  const std::vector<FunctionComplexity>& functions);
std::optional<std::string> read_file_string(const fs::path& path);

}  // namespace diff_detail

#endif
