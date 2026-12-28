#ifndef PATH_UTILS_H
#define PATH_UTILS_H

#include <filesystem>
#include <system_error>

namespace path_utils {

using path = std::filesystem::path;

inline path normalize_path(path value) {
  value = value.lexically_normal();
  while (value.has_parent_path() && value.filename().empty() &&
         value != value.root_path())
    value = value.parent_path();
  return value;
}

inline bool path_within_components(const path& root, const path& candidate) {
  auto root_it = root.begin();
  auto cand_it = candidate.begin();
  for (; root_it != root.end(); ++root_it, ++cand_it) {
    if (cand_it == candidate.end() || *root_it != *cand_it) return false;
  }
  return true;
}

inline bool find_existing_ancestor(const path& input, path& existing) {
  existing = input;
  while (true) {
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(existing, ec);
    if (!ec && std::filesystem::exists(status)) return true;
    if (ec && ec != std::errc::no_such_file_or_directory) return false;
    const path parent = existing.parent_path();
    if (parent.empty() || parent == existing) return false;
    existing = parent;
  }
}

inline bool resolve_with_canonical_prefix(const path& input, path& resolved) {
  std::error_code ec;
  path absolute = std::filesystem::absolute(input, ec);
  if (ec) return false;
  absolute = normalize_path(absolute);
  path existing;
  if (!find_existing_ancestor(absolute, existing)) return false;
  std::error_code canonical_ec;
  const path canonical_prefix =
    std::filesystem::canonical(existing, canonical_ec);
  if (canonical_ec) return false;
  resolved =
    normalize_path(canonical_prefix / absolute.lexically_relative(existing));
  return true;
}

// Resolve both paths through their canonical prefixes. Used by cache paths,
// where relative inputs are already relative to the process directory.
inline bool is_within_canonical(const path& root, const path& candidate) {
  path resolved_root;
  path resolved_candidate;
  if (!resolve_with_canonical_prefix(root, resolved_root) ||
      !resolve_with_canonical_prefix(candidate, resolved_candidate))
    return false;
  return path_within_components(resolved_root, resolved_candidate);
}

// Check a config path against the project root. Relative candidates resolve
// against the root, and a lexical escape fails before symlink resolution.
inline bool is_within_project(const path& root, const path& candidate_input) {
  std::error_code ec;
  const path absolute_root = std::filesystem::absolute(root, ec);
  if (ec) return false;
  const path normalized_root = normalize_path(absolute_root);
  const path joined = normalize_path(candidate_input.is_absolute()
                                       ? candidate_input
                                       : normalized_root / candidate_input);
  if (!path_within_components(normalized_root, joined)) return false;

  std::error_code root_ec;
  const path canonical_root =
    std::filesystem::canonical(normalized_root, root_ec);
  if (root_ec) return false;

  path existing;
  if (!find_existing_ancestor(joined, existing)) return false;
  std::error_code canonical_ec;
  const path canonical_prefix =
    std::filesystem::canonical(existing, canonical_ec);
  if (canonical_ec) return false;
  return path_within_components(canonical_root, canonical_prefix);
}

}  // namespace path_utils

#endif
