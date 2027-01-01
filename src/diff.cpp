#include "../include/diff.h"

#include <algorithm>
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

#include "../include/file_operations.h"
#include "../include/function_identity.h"
#include "../include/gitignore.h"
#include "../include/ignore_stack_cache.h"
#include "../include/languages.h"
#include "../include/markers.h"
#include "../include/output.h"
#include "../include/ts_handles.h"

#include "../include/diff_internal.h"

namespace {

using diff_detail::analyze_new_visible;
using diff_detail::analyze_old_visible;
using diff_detail::append_entries_for_file;
using diff_detail::canonical_or_lexical;
using diff_detail::Change;
using diff_detail::changed_files;
using diff_detail::ComparedFile;
using diff_detail::compute_bodies;
using diff_detail::compute_ignored_by_change;
using diff_detail::Coverage;
using diff_detail::drop_marked_for_content;
using diff_detail::git_blob;
using diff_detail::keyed_complexities;
using diff_detail::query_git_root;
using diff_detail::read_file_string;
using diff_detail::RepositoryLocator;
using diff_detail::selected_language;
using diff_detail::slashed;
using diff_detail::to_slashes;
using diff_detail::Unresolved;
using diff_detail::UnresolvedKind;

std::string selection_name(const std::map<std::string, std::string>& current,
                           const fs::path& root,
                           const std::string& path_from_root,
                           const fs::path& invocation) {
  auto it = current.find(path_from_root);
  if (it != current.end()) return it->second;
  const fs::path absolute =
    (root / fs::path(path_from_root)).lexically_normal();
  const fs::path relative = absolute.lexically_relative(invocation);
  if (!relative.empty() && !relative.is_absolute()) {
    auto first = relative.begin();
    if (first == relative.end() || *first != "..") return slashed(relative);
  }
  return slashed(absolute);
}
std::optional<std::string> removed_display(
  const std::map<std::string, std::string>& current, const fs::path& root,
  const std::string& path_from_root, const Coverage& coverage,
  const fs::path& invocation) {
  if (current.contains(path_from_root)) return std::nullopt;
  const fs::path absolute = root / fs::path(path_from_root);
  std::error_code ec;
  const auto status = fs::symlink_status(absolute, ec);
  if (!ec && fs::exists(status)) return std::nullopt;
  if (!coverage.covers(absolute)) return std::nullopt;
  return selection_name(current, root, path_from_root, invocation);
}

void add_unresolved_warnings(DiffResult& result,
                             const std::vector<Unresolved>& unresolved,
                             const std::string& git_ref) {
  std::vector<std::string> outside;
  for (const auto& item : unresolved)
    if (item.kind == UnresolvedKind::Outside) outside.push_back(item.file_path);
  if (outside.size() == 1) {
    result.warnings.push_back(
      outside[0] +
      " is not inside a git repository, so all its functions report as NEW.");
  } else if (outside.size() > 1) {
    result.warnings.push_back(
      outside[0] + " and " + std::to_string(outside.size() - 1) +
      " other file(s) are not inside a git repository, so all their "
      "functions report as NEW.");
  }
  struct Cause {
    UnresolvedKind kind{UnresolvedKind::Outside};
    std::string repository;
    std::string commit;
    std::size_t count{0};
  };
  std::vector<Cause> causes;
  for (const auto& item : unresolved) {
    if (item.kind == UnresolvedKind::Outside) continue;
    auto it = std::ranges::find_if(causes, [&](const Cause& cause) {
      return cause.kind == item.kind && cause.repository == item.repository &&
             cause.commit == item.commit;
    });
    if (it == causes.end()) {
      causes.push_back(Cause{.kind = item.kind,
                             .repository = item.repository,
                             .commit = item.commit,
                             .count = 1});
    } else {
      ++it->count;
    }
  }
  for (const auto& cause : causes) {
    std::string text;
    switch (cause.kind) {
      case UnresolvedKind::UnknownRef:
        text =
          "\"" + git_ref + "\" does not name a commit in " + cause.repository;
        break;
      case UnresolvedKind::NotPinned:
        text = cause.repository +
               " sits inside another repository but is not pinned there at "
               "\"" +
               git_ref + "\"";
        break;
      case UnresolvedKind::PinnedCommitMissing:
        text = cause.repository + " is pinned at \"" + git_ref +
               "\" to commit " + cause.commit + ", which it does not have";
        break;
      case UnresolvedKind::Outside:
        continue;
    }
    result.warnings.push_back(text + ", so all functions in its " +
                              std::to_string(cause.count) +
                              " analyzed file(s) report as NEW.");
  }
}

std::map<std::string, std::string> staged_current_map(
  const std::vector<FileComplexity>& files, const fs::path& root,
  const fs::path& invocation) {
  std::map<std::string, std::string> current_map;
  for (const auto& file : files) {
    const fs::path absolute =
      canonical_or_lexical(invocation / fs::path(file.path));
    const fs::path relative = absolute.lexically_relative(root);
    if (relative.empty() || relative.is_absolute()) continue;
    auto first = relative.begin();
    if (first != relative.end() && *first == "..") continue;
    current_map[to_slashes(relative.generic_string())] = file.path;
  }
  return current_map;
}

std::optional<ComparedFile> build_staged_new_file(
  const Change& change, const std::string& git_ref, const fs::path& root,
  const fs::path& invocation,
  const std::map<std::string, std::string>& current_map,
  const Coverage& coverage) {
  if (!change.new_path.has_value() || !change.new_regular) return std::nullopt;
  const fs::path abs_new =
    canonical_or_lexical(root / fs::path(*change.new_path));
  if (!coverage.covers(abs_new)) return std::nullopt;
  const std::string display =
    selection_name(current_map, root, *change.new_path, invocation);
  std::optional<std::string> old_path;
  if (change.old_path.has_value() && change.old_regular &&
      (*change.old_path == *change.new_path ||
       coverage.covers(
         canonical_or_lexical(root / fs::path(*change.old_path))))) {
    old_path = *change.old_path;
  }
  ComparedFile compared;
  compared.repo_id = 0;
  compared.display_path = display;
  compared.old_path_for_language = old_path.value_or(*change.new_path);
  compared.new_path_for_language = *change.new_path;
  compared.old_path_from_root = old_path.value_or("");
  if (old_path.has_value())
    compared.old_content = git_blob(root, git_ref + ":" + *old_path);
  compared.new_content = git_blob(root, ":0:" + *change.new_path);
  analyze_old_visible(compared);
  analyze_new_visible(compared);
  return compared;
}

std::optional<ComparedFile> build_staged_deleted_file(
  const Change& change, const std::string& git_ref, const fs::path& root,
  const fs::path& invocation,
  const std::map<std::string, std::string>& current_map,
  const Coverage& coverage) {
  if (!change.old_path.has_value() || !change.old_regular) return std::nullopt;
  const fs::path abs_old =
    canonical_or_lexical(root / fs::path(*change.old_path));
  if (!coverage.covers(abs_old)) return std::nullopt;
  ComparedFile compared;
  compared.repo_id = 0;
  compared.display_path =
    selection_name(current_map, root, *change.old_path, invocation);
  compared.old_path_for_language = *change.old_path;
  compared.new_path_for_language = *change.old_path;
  compared.old_path_from_root = *change.old_path;
  compared.old_content = git_blob(root, git_ref + ":" + *change.old_path);
  analyze_old_visible(compared);
  return compared;
}

void finish_staged_new(DiffResult& result, ComparedFile& compared,
                       std::vector<ComparedFile>& compared_files) {
  auto old_map = keyed_complexities(compared.old_visible);
  const auto new_map = keyed_complexities(compared.new_visible);
  const Language new_lang = language_from_path(compared.new_path_for_language);
  drop_marked_for_content(old_map, new_map, compared.new_content, new_lang,
                          compared.new_path_for_language);
  append_entries_for_file(result.report, compared, old_map, new_map);
  auto ignored = compute_ignored_by_change(
    compared.display_path, compared.old_content, compared.new_content, new_lang,
    compared.new_path_for_language);
  result.report.ignored_by_change.insert(result.report.ignored_by_change.end(),
                                         ignored.begin(), ignored.end());
  compared_files.push_back(std::move(compared));
}

void finish_staged_deleted(DiffResult& result, ComparedFile& compared,
                           std::vector<ComparedFile>& compared_files) {
  const auto old_map = keyed_complexities(compared.old_visible);
  const std::map<std::string, unsigned int> empty_map;
  append_entries_for_file(result.report, compared, old_map, empty_map);
  compared_files.push_back(std::move(compared));
}

void apply_diff_verdicts(DiffResult& result,
                         const std::vector<ComparedFile>& compared_files,
                         unsigned int max_complexity_allowed) {
  const auto body_data = compute_bodies(compared_files, result.report.entries,
                                        max_complexity_allowed);
  result.verdicts =
    compute_verdicts(result.report.entries, max_complexity_allowed,
                     body_data.entry_bodies, body_data.counts);
  result.has_verdicts = true;
  result.diff_ok = true;
  for (const auto& verdict : result.verdicts)
    if (verdict.kind == VerdictKind::Fails) result.diff_ok = false;
}

void process_staged_change(
  const Change& change, const std::string& git_ref, const fs::path& root,
  const fs::path& invocation,
  const std::map<std::string, std::string>& current_map,
  const Coverage& coverage, DiffResult& result,
  std::vector<ComparedFile>& compared_files) {
  if (change.new_path.has_value()) {
    auto compared = build_staged_new_file(change, git_ref, root, invocation,
                                          current_map, coverage);
    if (compared.has_value())
      finish_staged_new(result, *compared, compared_files);
    return;
  }
  if (!change.old_path.has_value()) return;
  auto compared = build_staged_deleted_file(change, git_ref, root, invocation,
                                            current_map, coverage);
  if (compared.has_value())
    finish_staged_deleted(result, *compared, compared_files);
}

DiffResult compute_staged_diff(const std::vector<FileComplexity>& files,
                               const DiffOptions& options,
                               const Coverage& coverage,
                               const fs::path& invocation) {
  DiffResult result;
  result.git_ref = options.git_ref;
  result.enforce = options.enforce;
  result.label = options.git_ref + " (staged)";
  const auto root_opt = diff_detail::query_git_root(invocation);
  if (!root_opt.has_value()) {
    result.staged_unavailable = true;
    return result;
  }
  const fs::path& root = *root_opt;
  result.report_available = true;
  const auto current_map = staged_current_map(files, root, invocation);
  bool diff_ok = false;
  const auto changes = changed_files(options.git_ref, root, true, diff_ok);
  std::vector<ComparedFile> compared_files;
  if (diff_ok) {
    for (const auto& change : changes)
      process_staged_change(change, options.git_ref, root, invocation,
                            current_map, coverage, result, compared_files);
  }
  if (options.enforce)
    apply_diff_verdicts(result, compared_files, options.max_complexity_allowed);
  return result;
}

}  // namespace

DiffStatus DiffEntry::status() const {
  if (!old_complexity.has_value()) return DiffStatus::New;
  if (!new_complexity.has_value()) return DiffStatus::Removed;
  const unsigned int old_value = *old_complexity;
  const unsigned int new_value = *new_complexity;
  if (new_value > old_value) return DiffStatus::Regressed;
  if (new_value < old_value) return DiffStatus::Improved;
  return DiffStatus::Unchanged;
}

long long DiffEntry::delta() const {
  if (!old_complexity.has_value() || !new_complexity.has_value()) return 0;
  return static_cast<long long>(*new_complexity) -
         static_cast<long long>(*old_complexity);
}

namespace {

bool status_can_fail(DiffStatus status) {
  return status == DiffStatus::Regressed || status == DiffStatus::New;
}

void mark_failed_verdicts(const std::vector<DiffEntry>& entries,
                          unsigned int max_complexity_allowed,
                          std::vector<Verdict>& verdicts) {
  for (std::size_t i = 0; i < entries.size(); ++i) {
    if (status_can_fail(entries[i].status()) &&
        entries[i].new_complexity.value_or(0) > max_complexity_allowed)
      verdicts[i].kind = VerdictKind::Fails;
  }
}

struct VerdictGroup {
  std::vector<std::size_t> added;
  std::vector<std::size_t> removed;
};

std::optional<std::string> eligible_body_key(
  std::size_t index,
  const std::vector<std::optional<std::string>>& entry_bodies,
  const std::map<std::string, std::pair<std::size_t, std::size_t>>&
    body_counts) {
  if (index >= entry_bodies.size() || !entry_bodies[index].has_value())
    return std::nullopt;
  std::string key = entry_bodies[index].value_or("");
  auto count_it = body_counts.find(key);
  if (count_it == body_counts.end()) return std::nullopt;
  if (count_it->second.second > count_it->second.first) return std::nullopt;
  return key;
}

void collect_verdict_groups(
  const std::vector<DiffEntry>& entries,
  const std::vector<std::optional<std::string>>& entry_bodies,
  const std::map<std::string, std::pair<std::size_t, std::size_t>>& body_counts,
  const std::vector<Verdict>& verdicts,
  std::map<std::string, VerdictGroup>& groups) {
  for (std::size_t i = 0; i < entries.size(); ++i) {
    const auto key = eligible_body_key(i, entry_bodies, body_counts);
    if (!key.has_value()) continue;
    const DiffStatus status = entries[i].status();
    if (status == DiffStatus::Removed) {
      groups[*key].removed.push_back(i);
    } else if (status == DiffStatus::New &&
               verdicts[i].kind == VerdictKind::Fails) {
      groups[*key].added.push_back(i);
    }
  }
}

void sort_added_by_complexity(std::vector<std::size_t>& added,
                              const std::vector<DiffEntry>& entries) {
  std::ranges::stable_sort(added, [&](std::size_t a, std::size_t b) {
    return entries[a].new_complexity.value_or(0) >
           entries[b].new_complexity.value_or(0);
  });
}

std::optional<std::size_t> best_replacement_position(
  const std::vector<std::size_t>& removed,
  const std::vector<DiffEntry>& entries, unsigned int complexity) {
  std::optional<std::size_t> best;
  unsigned int best_old = 0;
  for (std::size_t position = 0; position < removed.size(); ++position) {
    const unsigned int old_complexity =
      entries[removed[position]].old_complexity.value_or(0);
    if (old_complexity < complexity) continue;
    if (!best.has_value() || old_complexity < best_old) {
      best = position;
      best_old = old_complexity;
    }
  }
  return best;
}

void match_group_replacements(const std::vector<DiffEntry>& entries,
                              VerdictGroup& group,
                              std::vector<Verdict>& verdicts) {
  sort_added_by_complexity(group.added, entries);
  for (std::size_t index : group.added) {
    const unsigned int complexity = entries[index].new_complexity.value_or(0);
    const auto position =
      best_replacement_position(group.removed, entries, complexity);
    if (!position.has_value()) continue;
    const std::size_t removed_index = group.removed[*position];
    verdicts[index].kind = VerdictKind::Replaces;
    verdicts[index].replaces_index = removed_index;
    group.removed.erase(group.removed.begin() +
                        static_cast<std::ptrdiff_t>(*position));
  }
}

}  // namespace

std::vector<Verdict> compute_verdicts(
  const std::vector<DiffEntry>& entries, unsigned int max_complexity_allowed,
  const std::vector<std::optional<std::string>>& entry_bodies,
  const std::map<std::string, std::pair<std::size_t, std::size_t>>&
    body_counts) {
  std::vector<Verdict> verdicts(entries.size());
  mark_failed_verdicts(entries, max_complexity_allowed, verdicts);
  std::map<std::string, VerdictGroup> groups;
  collect_verdict_groups(entries, entry_bodies, body_counts, verdicts, groups);
  for (auto& [key, group] : groups) {
    (void)key;
    match_group_replacements(entries, group, verdicts);
  }
  return verdicts;
}

namespace {

struct GroupFile {
  std::size_t index{0};
  std::string path_from_root;
};

struct RepoGroup {
  fs::path root;
  std::string commit;
  std::vector<GroupFile> current_files;
};

struct PendingFile {
  bool present{false};
  ComparedFile compared;
  std::map<std::string, unsigned int> old_map;
  std::map<std::string, unsigned int> current_map;
};

struct DeletedPending {
  ComparedFile compared;
  std::map<std::string, unsigned int> old_map;
};

void add_unresolved_pending(const std::vector<FileComplexity>& files,
                            const fs::path& invocation, std::size_t index,
                            UnresolvedKind kind, std::string repository,
                            std::string commit,
                            std::vector<Unresolved>& unresolved,
                            std::vector<PendingFile>& pending) {
  const auto& file = files[index];
  const fs::path absolute =
    canonical_or_lexical(invocation / fs::path(file.path));
  unresolved.push_back(Unresolved{.file_path = file.path,
                                  .kind = kind,
                                  .repository = std::move(repository),
                                  .commit = std::move(commit)});
  PendingFile item;
  item.present = true;
  item.compared.repo_id = -1000 - static_cast<int>(index);
  item.compared.display_path = file.path;
  item.compared.old_path_for_language = file.path;
  item.compared.new_path_for_language = file.path;
  item.compared.new_visible = file.functions;
  item.compared.new_content = read_file_string(absolute);
  item.current_map = keyed_complexities(file.functions);
  pending[index] = std::move(item);
}

bool relative_path_from_root(const fs::path& root, const fs::path& absolute,
                             std::string& path_from_root) {
  const fs::path relative = absolute.lexically_relative(root);
  if (relative.empty() || relative.is_absolute()) return false;
  auto first = relative.begin();
  if (first != relative.end() && *first == "..") return false;
  path_from_root = to_slashes(relative.generic_string());
  return true;
}

std::size_t ensure_repo_group(const std::string& root_key, const fs::path& root,
                              const std::string& commit,
                              std::map<std::string, std::size_t>& group_of_root,
                              std::vector<RepoGroup>& groups) {
  auto group_it = group_of_root.find(root_key);
  if (group_it != group_of_root.end()) return group_it->second;
  const std::size_t group_id = groups.size();
  group_of_root[root_key] = group_id;
  groups.push_back(
    RepoGroup{.root = root, .commit = commit, .current_files = {}});
  return group_id;
}

void collect_repo_groups(const std::vector<FileComplexity>& files,
                         const fs::path& invocation, RepositoryLocator& locator,
                         std::vector<RepoGroup>& groups,
                         std::map<std::string, std::size_t>& group_of_root,
                         std::vector<Unresolved>& unresolved,
                         std::vector<PendingFile>& pending) {
  for (std::size_t index = 0; index < files.size(); ++index) {
    const auto& file = files[index];
    const fs::path absolute =
      canonical_or_lexical(invocation / fs::path(file.path));
    const auto located = locator.locate(absolute);
    if (!located.ok) {
      add_unresolved_pending(files, invocation, index, located.kind,
                             located.repository, located.missing_commit,
                             unresolved, pending);
      continue;
    }
    const fs::path& root = located.root;
    const std::string root_key = root.string();
    std::string path_from_root;
    if (!relative_path_from_root(root, absolute, path_from_root)) {
      add_unresolved_pending(files, invocation, index, UnresolvedKind::Outside,
                             {}, {}, unresolved, pending);
      continue;
    }
    const std::size_t group_id =
      ensure_repo_group(root_key, root, located.commit, group_of_root, groups);
    groups[group_id].current_files.push_back(
      GroupFile{.index = index, .path_from_root = path_from_root});
  }
}

std::map<std::string, std::string> repo_group_current_names(
  const RepoGroup& group, const std::vector<FileComplexity>& files) {
  std::map<std::string, std::string> current_names;
  for (const auto& item : group.current_files)
    current_names[item.path_from_root] = files[item.index].path;
  return current_names;
}

void index_changes_by_path(const std::vector<Change>& changes,
                           std::map<std::string, const Change*>& by_new,
                           std::map<std::string, const Change*>& by_old) {
  for (const auto& change : changes) {
    if (change.new_path.has_value()) by_new[*change.new_path] = &change;
    if (change.old_path.has_value()) by_old[*change.old_path] = &change;
  }
}

const Change* find_change_for_path(
  const std::map<std::string, const Change*>& by_new,
  const std::map<std::string, const Change*>& by_old,
  const std::string& path_from_root) {
  auto new_it = by_new.find(path_from_root);
  if (new_it != by_new.end()) return new_it->second;
  auto old_it = by_old.find(path_from_root);
  if (old_it != by_old.end()) return old_it->second;
  return nullptr;
}

bool is_renamed_old_path(const Change& change, const std::string& path) {
  return change.new_path.has_value() && *change.new_path == path &&
         change.old_path.has_value() && *change.old_path != path;
}

std::optional<std::string> renamed_old_path_spec(
  const Change& change, const std::map<std::string, std::string>& current_names,
  const fs::path& root, const Coverage& coverage, const fs::path& invocation) {
  if (!change.old_path.has_value() || !change.old_regular) return std::nullopt;
  if (!removed_display(current_names, root, *change.old_path, coverage,
                       invocation)
         .has_value())
    return std::nullopt;
  return change.old_path;
}

std::optional<std::string> old_spec_path_for_current(
  const GroupFile& item, const std::map<std::string, const Change*>& by_new,
  const std::map<std::string, const Change*>& by_old, bool old_missing_all,
  const std::map<std::string, std::string>& current_names, const fs::path& root,
  const Coverage& coverage, const fs::path& invocation) {
  if (old_missing_all) return std::nullopt;
  const Change* change =
    find_change_for_path(by_new, by_old, item.path_from_root);
  if (change == nullptr) return item.path_from_root;
  if (is_renamed_old_path(*change, item.path_from_root))
    return renamed_old_path_spec(*change, current_names, root, coverage,
                                 invocation);
  if (change->old_path.has_value() &&
      *change->old_path == item.path_from_root) {
    if (change->old_regular) return item.path_from_root;
    return std::nullopt;
  }
  if (change->old_path.has_value() && change->old_regular)
    return change->old_path;
  return std::nullopt;
}

void fill_pending_compared(PendingFile& item, const FileComplexity& file,
                           const std::string& path_from_root,
                           const std::optional<std::string>& old_spec_path,
                           const fs::path& root, const std::string& commit,
                           const fs::path& invocation, int repo_id) {
  item.present = true;
  ComparedFile& compared = item.compared;
  const fs::path absolute =
    canonical_or_lexical(invocation / fs::path(file.path));
  compared.repo_id = repo_id;
  compared.display_path = file.path;
  compared.old_path_for_language = old_spec_path.value_or(path_from_root);
  compared.new_path_for_language = file.path;
  compared.old_path_from_root = old_spec_path.value_or("");
  if (old_spec_path.has_value())
    compared.old_content = git_blob(root, commit + ":" + *old_spec_path);
  compared.new_content = read_file_string(absolute);
  analyze_old_visible(compared);
  compared.new_visible = file.functions;
}

void compute_pending_maps(PendingFile& item, const FileComplexity& file) {
  auto old_map = keyed_complexities(item.compared.old_visible);
  const auto current_map = keyed_complexities(file.functions);
  const Language new_lang = language_from_path(file.path);
  drop_marked_for_content(old_map, current_map, item.compared.new_content,
                          new_lang, file.path);
  item.old_map = std::move(old_map);
  item.current_map = current_map;
}

void compute_pending_ignored(PendingFile& item, const FileComplexity& file) {
  if (!item.compared.new_content.has_value()) return;
  if (item.compared.old_content.has_value() &&
      *item.compared.old_content == *item.compared.new_content)
    return;
  const Language new_lang = language_from_path(file.path);
  item.compared.ignored =
    compute_ignored_by_change(file.path, item.compared.old_content,
                              item.compared.new_content, new_lang, file.path);
}

void prepare_current_pending(PendingFile& item, const FileComplexity& file,
                             const GroupFile& group_file,
                             const std::optional<std::string>& old_spec_path,
                             const std::string& commit, int repo_id,
                             const fs::path& root, const fs::path& invocation) {
  fill_pending_compared(item, file, group_file.path_from_root, old_spec_path,
                        root, commit, invocation, repo_id);
  compute_pending_maps(item, file);
  compute_pending_ignored(item, file);
}

std::optional<DeletedPending> make_deleted_pending(
  const Change& change, int repo_id, const fs::path& root,
  const std::string& commit,
  const std::map<std::string, std::string>& current_names,
  const Coverage& coverage, const fs::path& invocation,
  const std::vector<Language>& languages) {
  if (change.new_path.has_value()) return std::nullopt;
  if (!change.old_path.has_value() || !change.old_regular) return std::nullopt;
  if (!selected_language(*change.old_path, languages)) return std::nullopt;
  auto display = removed_display(current_names, root, *change.old_path,
                                 coverage, invocation);
  if (!display.has_value()) return std::nullopt;
  DeletedPending item;
  ComparedFile& compared = item.compared;
  compared.repo_id = repo_id;
  compared.display_path = *display;
  compared.old_path_for_language = *change.old_path;
  compared.new_path_for_language = *display;
  compared.old_path_from_root = *change.old_path;
  compared.old_content = git_blob(root, commit + ":" + *change.old_path);
  analyze_old_visible(compared);
  item.old_map = keyed_complexities(compared.old_visible);
  return item;
}

void collect_group_deleted(
  const std::vector<Change>& changes, int repo_id, const fs::path& root,
  const std::string& commit,
  const std::map<std::string, std::string>& current_names,
  const Coverage& coverage, const fs::path& invocation,
  const std::vector<Language>& languages,
  std::vector<DeletedPending>& deleted_pending) {
  for (const auto& change : changes) {
    auto item =
      make_deleted_pending(change, repo_id, root, commit, current_names,
                           coverage, invocation, languages);
    if (!item.has_value()) continue;
    deleted_pending.push_back(std::move(*item));
  }
}

void process_repo_group(const RepoGroup& group, std::size_t group_index,
                        const std::vector<FileComplexity>& files,
                        const DiffOptions& options, const Coverage& coverage,
                        const fs::path& invocation,
                        std::vector<PendingFile>& pending,
                        std::vector<DeletedPending>& deleted_pending) {
  const auto current_names = repo_group_current_names(group, files);
  bool diff_ok = false;
  const auto changes = changed_files(group.commit, group.root, false, diff_ok);
  const bool old_missing_all = !diff_ok;
  std::map<std::string, const Change*> by_new;
  std::map<std::string, const Change*> by_old;
  index_changes_by_path(changes, by_new, by_old);
  for (const auto& item : group.current_files) {
    const std::size_t index = item.index;
    const auto& file = files[index];
    const auto old_spec_path = old_spec_path_for_current(
      item, by_new, by_old, old_missing_all, current_names, group.root,
      coverage, invocation);
    PendingFile pending_item;
    prepare_current_pending(pending_item, file, item, old_spec_path,
                            group.commit, static_cast<int>(group_index),
                            group.root, invocation);
    pending[index] = std::move(pending_item);
  }
  collect_group_deleted(changes, static_cast<int>(group_index), group.root,
                        group.commit, current_names, coverage, invocation,
                        options.languages, deleted_pending);
}

void assemble_pending_results(DiffResult& result,
                              std::vector<PendingFile>& pending,
                              std::vector<DeletedPending>& deleted_pending,
                              std::vector<ComparedFile>& compared_files) {
  for (auto& item : pending) {
    if (!item.present) continue;
    append_entries_for_file(result.report, item.compared, item.old_map,
                            item.current_map);
    result.report.ignored_by_change.insert(
      result.report.ignored_by_change.end(), item.compared.ignored.begin(),
      item.compared.ignored.end());
    compared_files.push_back(item.compared);
  }
  for (auto& item : deleted_pending) {
    const std::map<std::string, unsigned int> empty_map;
    append_entries_for_file(result.report, item.compared, item.old_map,
                            empty_map);
    compared_files.push_back(item.compared);
  }
}

}  // namespace

DiffResult compute_run_diff(const std::vector<FileComplexity>& files,
                            const DiffOptions& options) {
  const fs::path invocation =
    canonical_or_lexical(fs::path(options.invocation_path));
  const Coverage coverage(options.paths, options.excludes, options.languages,
                          options.invocation_path);
  if (options.staged)
    return compute_staged_diff(files, options, coverage, invocation);

  DiffResult result;
  result.git_ref = options.git_ref;
  result.enforce = options.enforce;
  result.label = options.git_ref;
  if (files.empty()) return result;
  result.report_available = true;

  std::vector<RepoGroup> groups;
  std::map<std::string, std::size_t> group_of_root;
  std::vector<Unresolved> unresolved;
  RepositoryLocator locator(invocation, options.git_ref);
  std::vector<PendingFile> pending(files.size());
  collect_repo_groups(files, invocation, locator, groups, group_of_root,
                      unresolved, pending);

  std::vector<DeletedPending> deleted_pending;
  for (std::size_t group_index = 0; group_index < groups.size();
       ++group_index) {
    process_repo_group(groups[group_index], group_index, files, options,
                       coverage, invocation, pending, deleted_pending);
  }

  add_unresolved_warnings(result, unresolved, options.git_ref);
  std::vector<ComparedFile> compared_files;
  assemble_pending_results(result, pending, deleted_pending, compared_files);
  if (options.enforce)
    apply_diff_verdicts(result, compared_files, options.max_complexity_allowed);
  return result;
}
