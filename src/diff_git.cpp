#include "../include/diff_internal.h"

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
#include <utility>
#include <vector>

namespace diff_detail {

std::optional<fs::path> git_root(const fs::path& directory) {
  const auto out =
    run_git_in(directory, {"rev-parse", "--show-toplevel"}, kGitRootTimeout);
  if (!out.started || !out.success) return std::nullopt;
  const std::string value = trim_value(out.output);
  if (value.empty()) return std::nullopt;
  std::error_code ec;
  fs::path root = fs::canonical(fs::path(value), ec);
  if (ec) root = fs::path(value);
  return root;
}

std::optional<std::string> commit_id(const fs::path& root,
                                     const std::string& ref) {
  const auto out = run_git(
    root,
    {"rev-parse", "--verify", "--quiet", "--end-of-options", ref + "^{commit}"},
    kGitRootTimeout);
  if (!out.started || !out.success) return std::nullopt;
  std::string commit = trim_value(out.output);
  if (commit.empty()) return std::nullopt;
  return commit;
}

std::vector<std::string> split_gitlink_fields(const std::string& prefix) {
  std::vector<std::string> fields;
  std::size_t pos = 0;
  while (pos <= prefix.size()) {
    const std::size_t space = prefix.find(' ', pos);
    fields.push_back(prefix.substr(
      pos, space == std::string::npos ? std::string::npos : space - pos));
    if (space == std::string::npos) break;
    pos = space + 1;
  }
  return fields;
}

bool parse_gitlink_entry(const std::string& entry, const std::string& path,
                         std::vector<std::string>& fields) {
  const std::size_t tab = entry.find('\t');
  if (tab == std::string::npos || entry.substr(tab + 1) != path) return false;
  fields = split_gitlink_fields(entry.substr(0, tab));
  return !fields.empty() && fields[0] == "160000";
}

std::vector<std::string> gitlink_fields(const std::string& output,
                                        const std::string& path) {
  std::size_t start = 0;
  while (start <= output.size()) {
    const std::size_t nul = output.find('\0', start);
    const std::string entry = output.substr(
      start, nul == std::string::npos ? std::string::npos : nul - start);
    std::vector<std::string> fields;
    if (parse_gitlink_entry(entry, path, fields)) return fields;
    if (nul == std::string::npos) break;
    start = nul + 1;
  }
  return {};
}

std::optional<std::string> pinned_commit(const std::string& commit,
                                         const std::string& path,
                                         const fs::path& root) {
  const auto out =
    run_git(root, {"ls-tree", "-z", commit, "--", path}, kGitRootTimeout);
  if (!out.started || !out.success) return std::nullopt;
  const auto fields = gitlink_fields(out.output, path);
  if (fields.size() < 3) return std::nullopt;
  return fields[2];
}

bool has_control_char(const std::string& value) {
  for (const unsigned char c : value) {
    if (c < 0x20u || c == 0x7fu) return true;
  }
  return false;
}

bool utf8_lead(unsigned char byte, std::size_t& extra,
               unsigned int& codepoint) {
  if ((byte & 0xe0u) == 0xc0u) {
    extra = 1;
    codepoint = byte & 0x1fu;
    return true;
  }
  if ((byte & 0xf0u) == 0xe0u) {
    extra = 2;
    codepoint = byte & 0x0fu;
    return true;
  }
  if ((byte & 0xf8u) == 0xf0u) {
    extra = 3;
    codepoint = byte & 0x07u;
    return true;
  }
  return false;
}

bool utf8_continuations(const std::string& value, std::size_t start,
                        std::size_t extra, unsigned int& codepoint) {
  if (start + extra >= value.size()) return false;
  for (std::size_t j = 1; j <= extra; ++j) {
    const auto next = static_cast<unsigned char>(value[start + j]);
    if ((next & 0xc0u) != 0x80u) return false;
    codepoint = (codepoint << 6u) | (next & 0x3fu);
  }
  return true;
}

bool utf8_overlong(unsigned int codepoint, std::size_t extra) {
  if (extra == 1 && codepoint < 0x80u) return true;
  if (extra == 2 && codepoint < 0x800u) return true;
  if (extra == 3 && codepoint < 0x10000u) return true;
  return false;
}

bool utf8_valid_codepoint(unsigned int codepoint, std::size_t extra) {
  if (utf8_overlong(codepoint, extra)) return false;
  if (codepoint > 0x10ffffu) return false;
  return codepoint < 0xd800u || codepoint > 0xdfffu;
}

bool valid_utf8(const std::string& value) {
  std::size_t i = 0;
  while (i < value.size()) {
    const auto byte = static_cast<unsigned char>(value[i]);
    if (byte < 0x80u) {
      ++i;
      continue;
    }
    std::size_t extra = 0;
    unsigned int codepoint = 0;
    if (!utf8_lead(byte, extra, codepoint)) return false;
    if (!utf8_continuations(value, i, extra, codepoint)) return false;
    if (!utf8_valid_codepoint(codepoint, extra)) return false;
    i += extra + 1;
  }
  return true;
}

std::optional<std::string> git_blob(const fs::path& root,
                                    const std::string& spec) {
  if (has_control_char(spec)) return std::nullopt;
  const auto out = run_git(root, {"cat-file", "blob", spec}, kGitTimeout);
  if (!out.started || !out.success || out.output_too_large) return std::nullopt;
  if (out.output.size() > kMaxBlobBytes) return std::nullopt;
  if (!valid_utf8(out.output)) return std::nullopt;
  return out.output;
}

bool is_regular_mode(const std::string& mode) {
  return mode == "100644" || mode == "100755";
}

std::vector<std::string> split_nul_fields(const std::string& output) {
  std::vector<std::string> fields;
  std::size_t start = 0;
  for (std::size_t i = 0; i <= output.size(); ++i) {
    if (i == output.size() || output[i] == '\0') {
      fields.push_back(output.substr(start, i - start));
      start = i + 1;
    }
  }
  return fields;
}

std::vector<std::string> split_header_parts(const std::string& header) {
  std::vector<std::string> parts;
  std::size_t pos = 1;
  while (pos <= header.size()) {
    const std::size_t space = header.find(' ', pos);
    if (space == std::string::npos) {
      parts.push_back(header.substr(pos));
      break;
    }
    parts.push_back(header.substr(pos, space - pos));
    pos = space + 1;
  }
  return parts;
}

bool status_is(const std::string& status, char code) {
  return !status.empty() && status.front() == code;
}

bool is_rename_status(const std::string& status) {
  return status_is(status, 'R') || status_is(status, 'C');
}

void assign_change_paths(const std::string& status, const std::string& path,
                         const std::optional<std::string>& new_path,
                         Change& change) {
  if (new_path.has_value()) {
    if (status_is(status, 'R')) change.old_path = path;
    change.new_path = *new_path;
    return;
  }
  if (status_is(status, 'A')) {
    change.new_path = path;
    return;
  }
  if (status_is(status, 'D')) {
    change.old_path = path;
    return;
  }
  change.old_path = path;
  change.new_path = path;
}

std::optional<Change> parse_change(const std::vector<std::string>& fields,
                                   std::size_t& index) {
  const std::string& header = fields[index];
  if (header.empty() || header.front() != ':') return std::nullopt;
  ++index;
  if (index >= fields.size()) return std::nullopt;
  const auto parts = split_header_parts(header);
  if (parts.size() < 5) return std::nullopt;
  const std::string& old_mode = parts[0];
  const std::string& new_mode = parts[1];
  const std::string& status = parts[4];
  const std::string& path = fields[index++];
  std::optional<std::string> new_path;
  if (is_rename_status(status)) {
    if (index >= fields.size()) return std::nullopt;
    new_path = fields[index++];
  }
  Change change;
  change.old_regular = is_regular_mode(old_mode);
  change.new_regular = is_regular_mode(new_mode);
  assign_change_paths(status, path, new_path, change);
  return change;
}

std::vector<Change> parse_raw(const std::string& output) {
  const auto fields = split_nul_fields(output);
  std::vector<Change> changes;
  std::size_t index = 0;
  while (index < fields.size()) {
    auto change = parse_change(fields, index);
    if (!change.has_value()) break;
    changes.push_back(std::move(*change));
  }
  return changes;
}

std::vector<Change> changed_files(const std::string& ref, const fs::path& root,
                                  bool staged, bool& ok) {
  std::vector<std::string> args = {
    "diff", "--raw", "-z", "--no-color", "-M", "--diff-filter=ACMRDT"};
  if (staged) args.emplace_back("--cached");
  args.emplace_back("--end-of-options");
  args.push_back(ref);
  args.emplace_back("--");
  const auto out = run_git(root, args);
  if (!out.started || !out.success) {
    ok = false;
    return {};
  }
  ok = true;
  return parse_raw(out.output);
}

}  // namespace diff_detail
