#include "../include/snapshot.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <nlohmann/json.hpp>

#include "../include/function_identity.h"

namespace {

namespace fs = std::filesystem;
using ordered_json = nlohmann::ordered_json;
constexpr std::size_t kMaxSnapshotBytes =
  static_cast<std::size_t>(64) * 1024u * 1024u;

std::vector<SnapshotFile> make_keyed_files(
  const std::vector<FileComplexity>& files) {
  std::vector<SnapshotFile> out;
  out.reserve(files.size());
  for (const auto& file : files) {
    SnapshotFile snapshot_file;
    snapshot_file.path = file.path;
    snapshot_file.file_name = file.file_name;
    const auto keys = identity::function_keys(file.functions);
    snapshot_file.functions.reserve(file.functions.size());
    for (std::size_t i = 0; i < file.functions.size(); ++i) {
      snapshot_file.functions.emplace_back(keys[i],
                                           file.functions[i].complexity);
    }
    out.push_back(std::move(snapshot_file));
  }
  return out;
}

bool path_within(const fs::path& root, const fs::path& candidate) {
  std::error_code ec;
  const fs::path real_root = fs::canonical(root, ec);
  if (ec) return false;
  ec.clear();
  const fs::path real_candidate = fs::canonical(candidate, ec);
  if (ec) return false;
  auto root_it = real_root.begin();
  auto candidate_it = real_candidate.begin();
  for (; root_it != real_root.end(); ++root_it, ++candidate_it) {
    if (candidate_it == real_candidate.end() || *root_it != *candidate_it)
      return false;
  }
  return true;
}

bool parse_snapshot_file_entry(const ordered_json& item, SnapshotFile& file,
                               std::string& error) {
  if (!item.is_object() || !item.contains("path") ||
      !item["path"].is_string() || !item.contains("file_name") ||
      !item["file_name"].is_string() || !item.contains("functions") ||
      !item["functions"].is_array()) {
    error = "Failed to parse snapshot JSON: invalid file entry";
    return false;
  }
  file.path = item["path"].get<std::string>();
  file.file_name = item["file_name"].get<std::string>();
  for (const auto& fn : item["functions"]) {
    if (!fn.is_object() || !fn.contains("name") || !fn["name"].is_string() ||
        !fn.contains("complexity") || !fn["complexity"].is_number_unsigned()) {
      error = "Failed to parse snapshot JSON: invalid function entry";
      return false;
    }
    file.functions.emplace_back(fn["name"].get<std::string>(),
                                fn["complexity"].get<unsigned int>());
  }
  return true;
}

bool parse_snapshot_json(const std::string& content,
                         std::vector<SnapshotFile>& out, std::string& error) {
  try {
    const ordered_json doc = ordered_json::parse(content);
    if (!doc.is_array()) {
      error = "Failed to parse snapshot JSON: expected an array";
      return false;
    }
    out.clear();
    for (const auto& item : doc) {
      SnapshotFile file;
      if (!parse_snapshot_file_entry(item, file, error)) return false;
      out.push_back(std::move(file));
    }
  } catch (const nlohmann::json::exception& e) {
    error = std::string("Failed to parse snapshot JSON: ") + e.what();
    return false;
  }
  return true;
}

bool load_snapshot_file(const std::string& path, std::vector<SnapshotFile>& out,
                        std::string& error) {
  const fs::path target(path);
  const fs::path parent =
    target.parent_path().empty() ? fs::path(".") : target.parent_path();
  if (!path_within(parent, target)) {
    error = "Failed to read snapshot file " + path +
            ": resolves outside the project directory";
    return false;
  }
  std::error_code ec;
  const auto status = fs::status(target, ec);
  if (ec || !fs::is_regular_file(status)) {
    error = "Failed to read snapshot file " + path + ": is not a regular file";
    return false;
  }
  const auto size = fs::file_size(target, ec);
  if (ec || size > kMaxSnapshotBytes) {
    error = "Failed to read snapshot file " + path + ": is larger than 64 MiB";
    return false;
  }
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) {
    error = "Failed to read snapshot file " + path;
    return false;
  }
  std::string content((std::istreambuf_iterator<char>(in)),
                      std::istreambuf_iterator<char>());
  if (content.size() > kMaxSnapshotBytes) {
    error = "Failed to read snapshot file " + path + ": is larger than 64 MiB";
    return false;
  }
  return parse_snapshot_json(content, out, error);
}

std::string snapshot_json(const std::vector<SnapshotFile>& files,
                          unsigned int max_complexity_allowed) {
  ordered_json array = ordered_json::array();
  for (const auto& file : files) {
    ordered_json entry = ordered_json::object();
    ordered_json functions = ordered_json::array();
    for (const auto& [name, complexity] : file.functions) {
      if (complexity <= max_complexity_allowed) continue;
      ordered_json fn = ordered_json::object();
      fn["name"] = name;
      fn["complexity"] = complexity;
      functions.push_back(std::move(fn));
    }
    if (functions.empty()) continue;
    entry["path"] = file.path;
    entry["file_name"] = file.file_name;
    entry["functions"] = std::move(functions);
    array.push_back(std::move(entry));
  }
  return array.dump(2);
}

std::string random_temp_suffix() {
  static std::atomic<std::uint64_t> counter{0};
  const auto stamp = static_cast<std::uint64_t>(
    std::chrono::steady_clock::now().time_since_epoch().count());
  std::uint64_t value = stamp;
  value ^= counter.fetch_add(1) * 0x9e3779b97f4a7c15ULL;
#ifdef _WIN32
  value ^= static_cast<std::uint64_t>(GetCurrentProcessId()) << 16u;
#else
  value ^= static_cast<std::uint64_t>(getpid()) << 16u;
#endif
  static constexpr std::string_view kHex = "0123456789abcdef";
  std::string suffix;
  suffix.reserve(16);
  for (unsigned int shift = 60; shift < 64; shift -= 4) {
    const auto nibble = static_cast<std::uint64_t>(
      (value >> shift) & static_cast<std::uint64_t>(0xfu));
    suffix.push_back(kHex[static_cast<std::size_t>(nibble)]);
    if (shift == 0) break;
  }
  return suffix;
}

bool write_snapshot_file(const std::string& path, const std::string& content,
                         std::string& error) {
  std::string detail;
  if (!atomic_write_file(std::filesystem::path(path), content, detail)) {
    error = "Failed to write snapshot file at " + path + ": " + detail;
    return false;
  }
  return true;
}

std::vector<SnapshotFile> existing_files(const std::vector<SnapshotFile>& files,
                                         const std::string& snapshot_path) {
  fs::path base = fs::path(snapshot_path).parent_path();
  if (base.empty()) base = ".";
  std::vector<SnapshotFile> out;
  for (const auto& file : files) {
    std::error_code ec;
    if (fs::exists(base / fs::path(file.path), ec) && !ec) out.push_back(file);
  }
  return out;
}

SnapshotMap build_snapshot_map(const std::vector<SnapshotFile>& files) {
  SnapshotMap map;
  for (const auto& file : files) {
    std::vector<FunctionComplexity> temporary;
    temporary.reserve(file.functions.size());
    for (const auto& [name, complexity] : file.functions) {
      FunctionComplexity fn;
      fn.name = name;
      fn.complexity = complexity;
      fn.row = 0;
      temporary.push_back(std::move(fn));
    }
    const auto keys = identity::function_keys(temporary);
    for (std::size_t i = 0; i < file.functions.size(); ++i) {
      map[SnapshotKey{file.path, file.file_name, keys[i]}] =
        file.functions[i].second;
    }
  }
  return map;
}

bool write_merged(const std::string& snapshot_path,
                  unsigned int max_complexity_allowed,
                  const std::vector<SnapshotFile>& existing,
                  const std::vector<SnapshotFile>& keyed_current,
                  std::string& error) {
  const auto merged = merge_snapshot_files(
    existing_files(existing, snapshot_path), keyed_current);
  return write_snapshot_file(
    snapshot_path, snapshot_json(merged, max_complexity_allowed), error);
}

enum class TempWriteResult : std::uint8_t { Done, Retry, Failed };

bool prepare_atomic_parent(const fs::path& path, fs::path& parent,
                           std::string& error) {
  error.clear();
  parent = path.parent_path();
  if (parent.empty()) parent = fs::path(".");
  std::error_code ec;
  if (!fs::exists(parent, ec)) {
    fs::create_directories(parent, ec);
    if (ec) {
      error = ec.message();
      return false;
    }
  } else if (ec || !fs::is_directory(parent, ec) || ec) {
    error = "target directory is not usable";
    return false;
  }
  return true;
}

#ifdef _WIN32
std::string windows_error_message(DWORD code) {
  return std::error_code(static_cast<int>(code), std::system_category())
    .message();
}

bool write_windows_content(HANDLE handle, const std::string& content,
                           std::string& error) {
  std::size_t offset = 0;
  while (offset < content.size()) {
    const DWORD chunk = static_cast<DWORD>(
      (std::min)(content.size() - offset, static_cast<std::size_t>(1u << 20)));
    DWORD written = 0;
    if (!WriteFile(handle, content.data() + offset, chunk, &written, nullptr) ||
        written == 0) {
      error = windows_error_message(GetLastError());
      return false;
    }
    offset += written;
  }
  return true;
}

TempWriteResult open_windows_temp(const fs::path& temp, HANDLE& handle,
                                  std::string& error) {
  handle = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                       FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle != INVALID_HANDLE_VALUE) return TempWriteResult::Done;
  const DWORD last_error = GetLastError();
  if (last_error == ERROR_FILE_EXISTS || last_error == ERROR_ALREADY_EXISTS)
    return TempWriteResult::Retry;
  error = windows_error_message(last_error);
  return TempWriteResult::Failed;
}

bool flush_windows_temp(HANDLE handle, std::string& error) {
  if (!FlushFileBuffers(handle)) {
    error = windows_error_message(GetLastError());
    return false;
  }
  return true;
}

bool close_windows_temp(HANDLE handle, bool prior_ok, std::string& error) {
  const bool closed = CloseHandle(handle) != 0;
  if (!closed && prior_ok) {
    error = "failed to close temporary file";
    return false;
  }
  return prior_ok;
}

TempWriteResult move_windows_temp(const fs::path& temp, const fs::path& target,
                                  std::string& error) {
  if (!MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) {
    error = windows_error_message(GetLastError());
    DeleteFileW(temp.c_str());
    return TempWriteResult::Failed;
  }
  return TempWriteResult::Done;
}

TempWriteResult write_windows_temp_file(const fs::path& temp,
                                        const fs::path& target,
                                        const std::string& content,
                                        std::string& error) {
  HANDLE handle = nullptr;
  const TempWriteResult opened = open_windows_temp(temp, handle, error);
  if (opened != TempWriteResult::Done) return opened;
  bool write_ok = write_windows_content(handle, content, error);
  if (write_ok) write_ok = flush_windows_temp(handle, error);
  write_ok = close_windows_temp(handle, write_ok, error);
  if (!write_ok) {
    DeleteFileW(temp.c_str());
    return TempWriteResult::Failed;
  }
  return move_windows_temp(temp, target, error);
}
#else
bool write_posix_content(int fd, const std::string& content,
                         std::string& error) {
  std::size_t offset = 0;
  while (offset < content.size()) {
    const ssize_t written =
      write(fd, content.data() + offset, content.size() - offset);
    if (written < 0) {
      if (errno == EINTR) continue;
      error = std::strerror(errno);
      return false;
    }
    if (written == 0) {
      error = "short write";
      return false;
    }
    offset += static_cast<std::size_t>(written);
  }
  return true;
}

void preserve_posix_mode(int fd, const fs::path& target) {
  struct stat previous{};
  if (lstat(target.c_str(), &previous) == 0 && S_ISREG(previous.st_mode))
    (void)fchmod(fd, previous.st_mode & static_cast<mode_t>(0777));
}

TempWriteResult open_posix_temp(const fs::path& temp, int& fd,
                                std::string& error) {
  fd = open(temp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
  if (fd >= 0) return TempWriteResult::Done;
  if (errno == EEXIST) return TempWriteResult::Retry;
  error = std::strerror(errno);
  return TempWriteResult::Failed;
}

bool sync_posix_temp(int fd, const fs::path& target, std::string& error) {
  preserve_posix_mode(fd, target);
  if (fsync(fd) != 0) {
    error = std::strerror(errno);
    return false;
  }
  return true;
}

bool close_posix_temp(int fd, bool prior_ok, std::string& error) {
  const bool closed = close(fd) == 0;
  if (!closed && prior_ok) {
    error = std::strerror(errno);
    return false;
  }
  return prior_ok;
}

TempWriteResult rename_posix_temp(const fs::path& temp, const fs::path& target,
                                  std::string& error) {
  if (rename(temp.c_str(), target.c_str()) != 0) {
    error = std::strerror(errno);
    (void)unlink(temp.c_str());
    return TempWriteResult::Failed;
  }
  return TempWriteResult::Done;
}

TempWriteResult write_posix_temp_file(const fs::path& temp,
                                      const fs::path& target,
                                      const std::string& content,
                                      std::string& error) {
  int fd = -1;
  const TempWriteResult opened = open_posix_temp(temp, fd, error);
  if (opened != TempWriteResult::Done) return opened;
  bool write_ok = write_posix_content(fd, content, error);
  if (write_ok) write_ok = sync_posix_temp(fd, target, error);
  write_ok = close_posix_temp(fd, write_ok, error);
  if (!write_ok) {
    (void)unlink(temp.c_str());
    return TempWriteResult::Failed;
  }
  return rename_posix_temp(temp, target, error);
}
#endif

}  // namespace

bool atomic_write_file(const fs::path& path, const std::string& content,
                       std::string& error) {
  fs::path parent;
  if (!prepare_atomic_parent(path, parent, error)) return false;
  const std::string base = path.filename().string();
  if (base.empty()) {
    error = "path has no file name";
    return false;
  }
  for (int attempt = 0; attempt < 128; ++attempt) {
    const fs::path temp =
      parent / ("." + base + "." + random_temp_suffix() + ".tmp");
#ifdef _WIN32
    const TempWriteResult result =
      write_windows_temp_file(temp, path, content, error);
#else
    const TempWriteResult result =
      write_posix_temp_file(temp, path, content, error);
#endif
    if (result == TempWriteResult::Retry) continue;
    return result == TempWriteResult::Done;
  }
  error = "no free temporary file name";
  return false;
}

std::string snapshot_location(const std::string& path,
                              const std::string& file_name) {
  if (path.empty()) return file_name;
  return (fs::path(path) / fs::path(file_name)).string();
}

std::vector<SnapshotFile> merge_snapshot_files(
  const std::vector<SnapshotFile>& existing,
  const std::vector<SnapshotFile>& current) {
  std::map<std::pair<std::string, std::string>, const SnapshotFile*>
    current_by_key;
  for (const auto& file : current)
    current_by_key[{file.path, file.file_name}] = &file;

  std::vector<SnapshotFile> merged;
  std::set<std::pair<std::string, std::string>> merged_keys;
  for (const auto& file : existing) {
    const auto key = std::make_pair(file.path, file.file_name);
    auto it = current_by_key.find(key);
    if (it != current_by_key.end()) {
      if (merged_keys.insert(key).second) merged.push_back(*it->second);
    } else if (merged_keys.insert(key).second) {
      merged.push_back(file);
    }
  }
  for (const auto& file : current) {
    const auto key = std::make_pair(file.path, file.file_name);
    if (merged_keys.insert(key).second) merged.push_back(file);
  }
  return merged;
}

namespace {

void append_snapshot_message(const SnapshotFile& file, const std::string& name,
                             unsigned int complexity,
                             unsigned int max_complexity_allowed,
                             const SnapshotMap& snapshot_map,
                             std::vector<std::string>& messages) {
  const SnapshotKey key{file.path, file.file_name, name};
  const auto it = snapshot_map.find(key);
  const std::string location =
    snapshot_location(file.path, file.file_name) + ":" + name;
  if (it == snapshot_map.end()) {
    messages.push_back(location + " exceeds " +
                       std::to_string(max_complexity_allowed) +
                       " but was not part of the snapshot.");
  } else if (complexity > it->second) {
    messages.push_back(location + " increased from " +
                       std::to_string(it->second) + " to " +
                       std::to_string(complexity) + ".");
  }
}

void collect_snapshot_messages(const std::vector<SnapshotFile>& keyed_files,
                               unsigned int max_complexity_allowed,
                               const SnapshotMap& snapshot_map,
                               std::vector<std::string>& messages) {
  for (const auto& file : keyed_files) {
    for (const auto& [name, complexity] : file.functions) {
      if (complexity <= max_complexity_allowed) continue;
      append_snapshot_message(file, name, complexity, max_complexity_allowed,
                              snapshot_map, messages);
    }
  }
}

}  // namespace

SnapshotEvaluation evaluate_snapshot(bool create, bool ignore, bool persist,
                                     const std::string& output_path,
                                     unsigned int max_complexity_allowed,
                                     const std::vector<FileComplexity>& files) {
  SnapshotEvaluation evaluation;
  evaluation.output_path = output_path;
  const auto keyed_files = make_keyed_files(files);

  std::vector<SnapshotFile> existing;
  const bool exists_before = fs::exists(output_path);
  if (exists_before &&
      !load_snapshot_file(output_path, existing, evaluation.error)) {
    evaluation.snapshot_ok = false;
    return evaluation;
  }

  if (create && persist &&
      !write_merged(output_path, max_complexity_allowed, existing, keyed_files,
                    evaluation.error)) {
    evaluation.snapshot_ok = false;
    return evaluation;
  }

  const bool exists = fs::exists(output_path);
  if (exists && (!exists_before || (create && persist)) &&
      !load_snapshot_file(output_path, existing, evaluation.error)) {
    evaluation.snapshot_ok = false;
    return evaluation;
  }

  evaluation.should_run = exists && !ignore;
  const SnapshotMap snapshot_map = build_snapshot_map(existing);
  if (!evaluation.should_run) {
    evaluation.snapshot_ok = true;
    return evaluation;
  }

  collect_snapshot_messages(keyed_files, max_complexity_allowed, snapshot_map,
                            evaluation.messages);
  evaluation.watermark_success = evaluation.messages.empty();
  evaluation.snapshot_ok = evaluation.watermark_success;
  evaluation.active_map = snapshot_map;
  if (evaluation.watermark_success && persist &&
      !write_merged(output_path, max_complexity_allowed, existing, keyed_files,
                    evaluation.error)) {
    evaluation.snapshot_ok = false;
    return evaluation;
  }
  return evaluation;
}
