#include "../include/diff.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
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
#include <poll.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cerrno>
#include <csignal>
#endif

#include "../include/file_operations.h"
#include "../include/function_identity.h"
#include "../include/gitignore.h"
#include "../include/languages.h"
#include "../include/output.h"

namespace {

namespace fs = std::filesystem;

enum class UnresolvedKind : std::uint8_t {
  Outside,
  UnknownRef,
  NotPinned,
  PinnedCommitMissing,
};

constexpr auto kGitTimeout = std::chrono::seconds(15);
constexpr auto kGitRootTimeout = std::chrono::seconds(10);
constexpr std::size_t kMaxProcessOutputBytes =
  static_cast<std::size_t>(32) * 1024u * 1024u;
constexpr std::size_t kMaxErrorOutputBytes =
  static_cast<std::size_t>(1024) * 1024u;
constexpr std::size_t kMaxBlobBytes =
  static_cast<std::size_t>(32) * 1024u * 1024u;

std::string to_slashes(std::string value) {
  std::ranges::replace(value, '\\', '/');
  return value;
}

std::string slashed(const fs::path& path) {
  return to_slashes(path.generic_string());
}

std::string path_argument(const fs::path& path) {
#ifdef _WIN32
  const auto text = path.u8string();
  return std::string(reinterpret_cast<const char*>(text.data()), text.size());
#else
  return path.string();
#endif
}

std::string trim_value(std::string value) {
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

#ifndef _WIN32
bool set_nonblocking(int fd) {
  const int flags = fcntl(fd, F_GETFL, 0);
  if (flags < 0) return false;
  const int updated = static_cast<int>(static_cast<unsigned int>(flags) |
                                       static_cast<unsigned int>(O_NONBLOCK));
  return fcntl(fd, F_SETFL, updated) == 0;
}

ProcessOutput run_process_posix(const std::string& program,
                                const std::vector<std::string>& args,
                                std::chrono::milliseconds timeout,
                                std::size_t max_output) {
  ProcessOutput result;
  std::array<int, 2> out_pipe{-1, -1};
  std::array<int, 2> err_pipe{-1, -1};
  auto close_pipe = [](std::array<int, 2>& fds) {
    if (fds[0] >= 0) (void)close(fds[0]);
    if (fds[1] >= 0) (void)close(fds[1]);
    fds[0] = -1;
    fds[1] = -1;
  };
  if (pipe(out_pipe.data()) != 0) return result;
  if (pipe(err_pipe.data()) != 0) {
    close_pipe(out_pipe);
    return result;
  }
  const int devnull = open("/dev/null", O_RDONLY);
  std::vector<std::string> storage;
  storage.reserve(args.size() + 1);
  storage.push_back(program);
  storage.insert(storage.end(), args.begin(), args.end());
  std::vector<char*> argv;
  argv.reserve(storage.size() + 1);
  for (auto& value : storage) argv.push_back(value.data());
  argv.push_back(nullptr);
  const pid_t pid = fork();
  if (pid < 0) {
    if (devnull >= 0) (void)close(devnull);
    close_pipe(out_pipe);
    close_pipe(err_pipe);
    return result;
  }
  if (pid == 0) {
    if (devnull >= 0) {
      (void)dup2(devnull, STDIN_FILENO);
      (void)close(devnull);
    }
    (void)dup2(out_pipe[1], STDOUT_FILENO);
    (void)dup2(err_pipe[1], STDERR_FILENO);
    (void)close(out_pipe[0]);
    (void)close(out_pipe[1]);
    (void)close(err_pipe[0]);
    (void)close(err_pipe[1]);
    execvp(program.c_str(), argv.data());
    _exit(127);
  }
  result.started = true;
  (void)close(out_pipe[1]);
  out_pipe[1] = -1;
  (void)close(err_pipe[1]);
  err_pipe[1] = -1;
  if (devnull >= 0) (void)close(devnull);
  (void)set_nonblocking(out_pipe[0]);
  (void)set_nonblocking(err_pipe[0]);
  bool out_open = true;
  bool err_open = true;
  bool reaped = false;
  bool status_valid = true;
  bool error_overflow = false;
  int status = 0;
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  std::array<char, 8192> buffer{};
  auto read_pipe = [&](int fd, bool& open, std::string& target,
                       std::size_t limit, bool& overflow,
                       bool stop_on_overflow) {
    while (open) {
      const ssize_t count = read(fd, buffer.data(), buffer.size());
      if (count > 0) {
        const auto bytes = static_cast<std::size_t>(count);
        if (target.size() < limit) {
          const std::size_t take = std::min(bytes, limit - target.size());
          target.append(buffer.data(), take);
          if (take < bytes) overflow = true;
        } else {
          overflow = true;
        }
        if (overflow && stop_on_overflow) return;
        continue;
      }
      if (count == 0) {
        open = false;
        return;
      }
      if (errno == EINTR) continue;
      if (errno == EAGAIN || errno == EWOULDBLOCK) return;
      open = false;
      return;
    }
  };
  while (true) {
    if (!reaped) {
      const pid_t waited = waitpid(pid, &status, WNOHANG);
      if (waited == pid) {
        reaped = true;
      } else if (waited < 0 && errno != EINTR) {
        reaped = true;
        status_valid = false;
      }
    }
    if (!out_open && !err_open && reaped) break;
    if (!reaped && std::chrono::steady_clock::now() >= deadline) {
      result.timed_out = true;
      (void)kill(pid, SIGKILL);
      while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
      }
      reaped = true;
      break;
    }
    int poll_ms = 10;
    if (!reaped) {
      const auto remaining =
        std::chrono::duration_cast<std::chrono::milliseconds>(
          deadline - std::chrono::steady_clock::now())
          .count();
      poll_ms = remaining <= 0
                  ? 0
                  : static_cast<int>(std::min<long long>(remaining, 10));
    }
    std::array<pollfd, 2> fds{};
    int count = 0;
    int out_index = -1;
    int err_index = -1;
    if (out_open) {
      out_index = count;
      fds[count++] = pollfd{.fd = out_pipe[0], .events = POLLIN};
    }
    if (err_open) {
      err_index = count;
      fds[count++] = pollfd{.fd = err_pipe[0], .events = POLLIN};
    }
    if (count > 0) {
      const int ready = poll(fds.data(), static_cast<nfds_t>(count), poll_ms);
      if (ready > 0) {
        const auto events =
          static_cast<unsigned int>(POLLIN | POLLHUP | POLLERR);
        if (out_index >= 0 &&
            (static_cast<unsigned int>(fds[out_index].revents) & events) != 0)
          read_pipe(out_pipe[0], out_open, result.output, max_output,
                    result.output_too_large, true);
        if (err_index >= 0 &&
            (static_cast<unsigned int>(fds[err_index].revents) & events) != 0)
          read_pipe(err_pipe[0], err_open, result.error_output,
                    std::min<std::size_t>(max_output, kMaxErrorOutputBytes),
                    error_overflow, false);
      }
    } else {
      (void)poll(nullptr, 0, poll_ms);
    }
    if (result.output_too_large) {
      if (!reaped) {
        (void)kill(pid, SIGKILL);
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        reaped = true;
      }
      break;
    }
  }
  close_pipe(out_pipe);
  close_pipe(err_pipe);
  result.success = reaped && status_valid && !result.timed_out &&
                   !result.output_too_large && WIFEXITED(status) &&
                   WEXITSTATUS(status) == 0;
  return result;
}
#else
std::wstring utf8_to_wide(const std::string& value) {
  if (value.empty()) return {};
  const int size = MultiByteToWideChar(
    CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0);
  if (size <= 0) return {};
  std::wstring out(static_cast<std::size_t>(size), L'\0');
  (void)MultiByteToWideChar(CP_UTF8, 0, value.data(),
                            static_cast<int>(value.size()), out.data(), size);
  return out;
}

void append_windows_arg(std::wstring& line, const std::string& value) {
  const std::wstring wide = utf8_to_wide(value);
  if (!line.empty()) line.push_back(L' ');
  bool needs_quotes = wide.empty();
  for (const wchar_t c : wide) {
    if (c == L' ' || c == L'\t' || c == L'"') {
      needs_quotes = true;
      break;
    }
  }
  if (!needs_quotes) {
    line += wide;
    return;
  }
  line.push_back(L'"');
  std::size_t backslashes = 0;
  for (const wchar_t c : wide) {
    if (c == L'\\') {
      ++backslashes;
      continue;
    }
    if (c == L'"') {
      line.append(backslashes * 2 + 1, L'\\');
      line.push_back(L'"');
      backslashes = 0;
      continue;
    }
    line.append(backslashes, L'\\');
    backslashes = 0;
    line.push_back(c);
  }
  line.append(backslashes * 2, L'\\');
  line.push_back(L'"');
}

ProcessOutput run_process_windows(const std::string& program,
                                  const std::vector<std::string>& args,
                                  std::chrono::milliseconds timeout,
                                  std::size_t max_output) {
  ProcessOutput result;
  SECURITY_ATTRIBUTES security{};
  security.nLength = sizeof(security);
  security.bInheritHandle = TRUE;
  HANDLE out_read = nullptr;
  HANDLE out_write = nullptr;
  HANDLE err_read = nullptr;
  HANDLE err_write = nullptr;
  auto close_handle = [](HANDLE& handle) {
    if (handle != nullptr && handle != INVALID_HANDLE_VALUE)
      (void)CloseHandle(handle);
    handle = nullptr;
  };
  if (!CreatePipe(&out_read, &out_write, &security, 0)) return result;
  if (!SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0)) {
    close_handle(out_read);
    close_handle(out_write);
    return result;
  }
  if (!CreatePipe(&err_read, &err_write, &security, 0)) {
    close_handle(out_read);
    close_handle(out_write);
    return result;
  }
  if (!SetHandleInformation(err_read, HANDLE_FLAG_INHERIT, 0)) {
    close_handle(out_read);
    close_handle(out_write);
    close_handle(err_read);
    close_handle(err_write);
    return result;
  }
  HANDLE null_input =
    CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (null_input == INVALID_HANDLE_VALUE) {
    close_handle(out_read);
    close_handle(out_write);
    close_handle(err_read);
    close_handle(err_write);
    return result;
  }
  std::wstring command_line;
  append_windows_arg(command_line, program);
  for (const auto& arg : args) append_windows_arg(command_line, arg);
  std::vector<wchar_t> mutable_command(command_line.begin(),
                                       command_line.end());
  mutable_command.push_back(L'\0');
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  startup.dwFlags = STARTF_USESTDHANDLES;
  startup.hStdInput = null_input;
  startup.hStdOutput = out_write;
  startup.hStdError = err_write;
  PROCESS_INFORMATION process{};
  const BOOL created =
    CreateProcessW(nullptr, mutable_command.data(), nullptr, nullptr, TRUE,
                   CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
  close_handle(out_write);
  close_handle(err_write);
  close_handle(null_input);
  if (!created) {
    close_handle(out_read);
    close_handle(err_read);
    return result;
  }
  result.started = true;
  close_handle(process.hThread);
  bool out_open = true;
  bool err_open = true;
  bool process_done = false;
  bool status_valid = true;
  bool error_overflow = false;
  DWORD exit_code = 0;
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  auto read_pipe = [&](HANDLE handle, bool& open, std::string& target,
                       std::size_t limit, bool& overflow,
                       bool stop_on_overflow) {
    while (open) {
      DWORD available = 0;
      if (!PeekNamedPipe(handle, nullptr, 0, nullptr, &available, nullptr)) {
        open = false;
        return;
      }
      if (available == 0) {
        if (process_done) open = false;
        return;
      }
      char buffer[8192];
      const DWORD want =
        std::min<DWORD>(available, static_cast<DWORD>(sizeof(buffer)));
      DWORD read_count = 0;
      if (!ReadFile(handle, buffer, want, &read_count, nullptr) ||
          read_count == 0) {
        open = false;
        return;
      }
      if (target.size() < limit) {
        const std::size_t take = std::min<std::size_t>(
          static_cast<std::size_t>(read_count), limit - target.size());
        target.append(buffer, take);
        if (take < static_cast<std::size_t>(read_count)) overflow = true;
      } else {
        overflow = true;
      }
      if (overflow && stop_on_overflow) return;
    }
  };
  while (!process_done || out_open || err_open) {
    if (!process_done) {
      if (std::chrono::steady_clock::now() >= deadline) {
        result.timed_out = true;
        (void)TerminateProcess(process.hProcess, 1);
        (void)WaitForSingleObject(process.hProcess, INFINITE);
        process_done = true;
        (void)GetExitCodeProcess(process.hProcess, &exit_code);
      } else {
        const DWORD waited = WaitForSingleObject(process.hProcess, 10);
        if (waited == WAIT_OBJECT_0) {
          process_done = true;
          (void)GetExitCodeProcess(process.hProcess, &exit_code);
        } else if (waited == WAIT_FAILED) {
          process_done = true;
          status_valid = false;
        }
      }
    }
    read_pipe(out_read, out_open, result.output, max_output,
              result.output_too_large, true);
    read_pipe(err_read, err_open, result.error_output,
              std::min<std::size_t>(max_output, kMaxErrorOutputBytes),
              error_overflow, false);
    if (result.output_too_large) {
      if (!process_done) {
        (void)TerminateProcess(process.hProcess, 1);
        (void)WaitForSingleObject(process.hProcess, INFINITE);
        process_done = true;
        (void)GetExitCodeProcess(process.hProcess, &exit_code);
      }
      break;
    }
  }
  close_handle(out_read);
  close_handle(err_read);
  close_handle(process.hProcess);
  result.success = status_valid && !result.timed_out &&
                   !result.output_too_large && process_done && exit_code == 0;
  return result;
}
#endif

ProcessOutput run_process(const std::string& program,
                          const std::vector<std::string>& args,
                          std::chrono::milliseconds timeout = kGitTimeout,
                          std::size_t max_output = kMaxProcessOutputBytes) {
#ifdef _WIN32
  return run_process_windows(program, args, timeout, max_output);
#else
  return run_process_posix(program, args, timeout, max_output);
#endif
}

ProcessOutput run_git(const fs::path& root,
                      const std::vector<std::string>& args,
                      std::chrono::milliseconds timeout = kGitTimeout) {
  std::vector<std::string> full;
  full.reserve(args.size() + 2);
  full.emplace_back("-C");
  full.push_back(path_argument(root));
  full.insert(full.end(), args.begin(), args.end());
  return run_process("git", full, timeout);
}

ProcessOutput run_git_in(const fs::path& directory,
                         const std::vector<std::string>& args,
                         std::chrono::milliseconds timeout = kGitTimeout) {
  std::vector<std::string> full;
  full.reserve(args.size() + 2);
  full.emplace_back("-C");
  full.push_back(path_argument(directory));
  full.insert(full.end(), args.begin(), args.end());
  return run_process("git", full, timeout);
}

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

std::vector<std::string> gitlink_fields(const std::string& output,
                                        const std::string& path) {
  std::size_t start = 0;
  while (start <= output.size()) {
    const std::size_t nul = output.find('\0', start);
    const std::string entry = output.substr(
      start, nul == std::string::npos ? std::string::npos : nul - start);
    const std::size_t tab = entry.find('\t');
    if (tab != std::string::npos && entry.substr(tab + 1) == path) {
      std::vector<std::string> fields;
      std::size_t pos = 0;
      const std::string prefix = entry.substr(0, tab);
      while (pos <= prefix.size()) {
        const std::size_t space = prefix.find(' ', pos);
        fields.push_back(prefix.substr(
          pos, space == std::string::npos ? std::string::npos : space - pos));
        if (space == std::string::npos) break;
        pos = space + 1;
      }
      if (!fields.empty() && fields[0] == "160000") return fields;
    }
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

bool tracks_gitlink(const std::string& path, const fs::path& root) {
  const auto out = run_git(
    root, {"--literal-pathspecs", "ls-files", "--stage", "-z", "--", path},
    kGitRootTimeout);
  if (!out.started || !out.success) return false;
  return !gitlink_fields(out.output, path).empty();
}

bool path_contains(const fs::path& root, const fs::path& candidate) {
  auto root_it = root.begin();
  auto candidate_it = candidate.begin();
  for (; root_it != root.end(); ++root_it, ++candidate_it) {
    if (candidate_it == candidate.end() || *root_it != *candidate_it)
      return false;
  }
  return true;
}

bool has_control_char(const std::string& value) {
  for (const unsigned char c : value) {
    if (c < 0x20u || c == 0x7fu) return true;
  }
  return false;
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
    if ((byte & 0xe0u) == 0xc0u) {
      extra = 1;
      codepoint = byte & 0x1fu;
    } else if ((byte & 0xf0u) == 0xe0u) {
      extra = 2;
      codepoint = byte & 0x0fu;
    } else if ((byte & 0xf8u) == 0xf0u) {
      extra = 3;
      codepoint = byte & 0x07u;
    } else {
      return false;
    }
    if (i + extra >= value.size()) return false;
    for (std::size_t j = 1; j <= extra; ++j) {
      const auto next = static_cast<unsigned char>(value[i + j]);
      if ((next & 0xc0u) != 0x80u) return false;
      codepoint = (codepoint << 6u) | (next & 0x3fu);
    }
    if ((extra == 1 && codepoint < 0x80u) ||
        (extra == 2 && codepoint < 0x800u) ||
        (extra == 3 && codepoint < 0x10000u) || codepoint > 0x10ffffu ||
        (codepoint >= 0xd800u && codepoint <= 0xdfffu))
      return false;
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

bool selected_language(const std::string& path,
                       const std::vector<Language>& filter) {
  const Language lang = language_from_path(path);
  if (lang == Language::Unknown) return false;
  if (filter.empty()) return true;
  return std::ranges::find(filter, lang) != filter.end();
}

fs::path canonical_or_lexical(const fs::path& path) {
  std::error_code ec;
  fs::path resolved = fs::weakly_canonical(path, ec);
  if (ec) resolved = fs::absolute(path, ec);
  if (ec) resolved = path;
  return resolved.lexically_normal();
}

fs::path resolve_argument(const std::string& raw, const fs::path& invocation) {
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

std::vector<std::string> split_csv_value(const std::string& value) {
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

class Coverage {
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
      const fs::path relative = file.lexically_relative(entry.path);
      if (relative.empty() || relative.is_absolute()) continue;
      auto first = relative.begin();
      if (first != relative.end() && *first == "..") continue;
      bool hidden = false;
      for (const auto& component : relative) {
        const std::string name = component.string();
        if (!name.empty() && name.front() == '.') {
          hidden = true;
          break;
        }
      }
      if (hidden) continue;
      const std::string rel_text = slashed(relative);
      if (excluded(rel_text) || excluded(relative_to_invocation(file)))
        continue;
      if (ignore_rules_hide(entry.path, file)) continue;
      return true;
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

  [[nodiscard]] bool ignore_rules_hide(const fs::path& directory,
                                       const fs::path& file) const {
    std::vector<ignore::RulesFile> stack;
    std::vector<fs::path> ancestors;
    for (fs::path cur = directory.parent_path(); !cur.empty();
         cur = cur.parent_path()) {
      ancestors.push_back(cur);
      if (cur == cur.root_path()) break;
      if (cur.parent_path() == cur) break;
    }
    std::ranges::reverse(ancestors);
    for (const auto& ancestor : ancestors) push_rules(ancestor, stack);
    push_rules(directory, stack);
    const fs::path relative = file.lexically_relative(directory);
    if (relative.empty() || relative.is_absolute()) return false;
    {
      fs::path current = directory;
      auto it = relative.begin();
      auto end = relative.end();
      for (; it != end; ++it) {
        auto next = it;
        ++next;
        if (next == end) break;
        current /= *it;
        std::error_code ec;
        if (fs::is_directory(current, ec) && !ec) push_rules(current, stack);
      }
    }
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

  struct Entry {
    fs::path path;
    bool directory{false};
  };

  fs::path invocation_;
  std::vector<Entry> entries_;
  std::vector<std::string> excludes_;
  std::vector<Language> languages_;
};

struct Change {
  std::optional<std::string> old_path;
  std::optional<std::string> new_path;
  bool old_regular{false};
  bool new_regular{false};
};

bool is_regular_mode(const std::string& mode) {
  return mode == "100644" || mode == "100755";
}

std::vector<Change> parse_raw(const std::string& output) {
  std::vector<std::string> fields;
  std::size_t start = 0;
  for (std::size_t i = 0; i <= output.size(); ++i) {
    if (i == output.size() || output[i] == '\0') {
      fields.push_back(output.substr(start, i - start));
      start = i + 1;
    }
  }
  std::vector<Change> changes;
  std::size_t index = 0;
  while (index < fields.size()) {
    const std::string& header = fields[index];
    if (header.empty() || header.front() != ':') break;
    ++index;
    if (index >= fields.size()) break;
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
    if (parts.size() < 5) break;
    const std::string& old_mode = parts[0];
    const std::string& new_mode = parts[1];
    const std::string status = parts[4];
    const std::string path = fields[index++];
    const bool renamed =
      !status.empty() && (status.front() == 'R' || status.front() == 'C');
    std::optional<std::string> new_path;
    if (renamed) {
      if (index >= fields.size()) break;
      new_path = fields[index++];
    }
    Change change;
    change.old_regular = is_regular_mode(old_mode);
    change.new_regular = is_regular_mode(new_mode);
    if (new_path.has_value()) {
      if (!status.empty() && status.front() == 'R') change.old_path = path;
      change.new_path = *new_path;
    } else if (!status.empty() && status.front() == 'A') {
      change.new_path = path;
    } else if (!status.empty() && status.front() == 'D') {
      change.old_path = path;
    } else {
      change.old_path = path;
      change.new_path = path;
    }
    changes.push_back(std::move(change));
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

struct ContentAnalysis {
  bool parsed{false};
  std::vector<FunctionComplexity> functions;
};

ContentAnalysis analyze_content(const std::string& content, Language lang,
                                const std::string& path, bool no_ignore) {
  ContentAnalysis result;
  const LanguageInfo* info = language_info(lang);
  if (info == nullptr) return result;
  TSParser* parser = ts_parser_new();
  if (parser == nullptr) return result;
  ts_parser_set_language(parser, info->grammar(path));
  try {
    auto analysis = analyze_file_complexity(content, parser, lang, false,
                                            no_ignore, false, 15);
    result.functions = std::move(analysis.functions);
    result.parsed = true;
  } catch (const std::runtime_error&) {
    result.parsed = false;
  }
  ts_parser_delete(parser);
  return result;
}

std::map<std::string, unsigned int> keyed_complexities(
  const std::vector<FunctionComplexity>& functions) {
  std::map<std::string, unsigned int> map;
  const auto keys = identity::function_keys(functions);
  for (std::size_t i = 0; i < functions.size(); ++i)
    map[keys[i]] = functions[i].complexity;
  return map;
}

void drop_marked(
  std::map<std::string, unsigned int>& old_map,
  const std::map<std::string, unsigned int>& current_map,
  const std::function<std::optional<std::map<std::string, unsigned int>>()>&
    unmarked) {
  bool all_present = true;
  for (const auto& [key, value] : old_map) {
    (void)value;
    if (!current_map.contains(key)) {
      all_present = false;
      break;
    }
  }
  if (all_present) return;
  const auto unmarked_map = unmarked();
  if (!unmarked_map.has_value()) return;
  for (auto it = old_map.begin(); it != old_map.end();) {
    if (!current_map.contains(it->first) && unmarked_map->contains(it->first)) {
      it = old_map.erase(it);
    } else {
      ++it;
    }
  }
}

bool is_function_node(const std::string& type) {
  return type.find("function") != std::string::npos ||
         type == "method_definition" || type == "arrow_function" ||
         type == "lambda_expression" || type == "method_signature";
}

void tokenize_node(TSNode node, const std::string& source, std::string& out) {
  const std::string type = ts_node_grammar_type(node);
  if (type == "comment") return;
  const uint32_t child_count = ts_node_child_count(node);
  if (child_count == 0) {
    const uint32_t start = ts_node_start_byte(node);
    const uint32_t end = ts_node_end_byte(node);
    if (start <= source.size() && end <= source.size() && start <= end) {
      out.append(source, start, end - start);
      out.push_back('\x1f');
    }
    return;
  }
  for (uint32_t i = 0; i < child_count; ++i)
    tokenize_node(ts_node_child(node, i), source, out);
}

struct BodyCandidate {
  unsigned int start_row{0};
  unsigned int end_row{0};
  std::string token;
};

void collect_body_candidates(TSNode node, const std::string& source,
                             std::vector<BodyCandidate>& out) {
  const std::string type = ts_node_grammar_type(node);
  if (type != "class_definition" && type != "class_declaration" &&
      type != "class" && type != "struct_specifier" &&
      type != "class_specifier" && is_function_node(type)) {
    const TSNode body = ts_node_child_by_field_name(node, "body", 4);
    if (!ts_node_is_null(body)) {
      BodyCandidate candidate;
      candidate.start_row = ts_node_start_point(node).row;
      candidate.end_row = ts_node_end_point(node).row;
      tokenize_node(body, source, candidate.token);
      out.push_back(std::move(candidate));
    }
  }
  const uint32_t count = ts_node_named_child_count(node);
  for (uint32_t i = 0; i < count; ++i)
    collect_body_candidates(ts_node_named_child(node, i), source, out);
}

using BodyMap = std::map<std::pair<std::string, unsigned int>, std::string>;

BodyMap extract_body_tokens(const std::string& content, Language lang,
                            const std::string& path,
                            const std::vector<FunctionComplexity>& functions) {
  BodyMap result;
  const LanguageInfo* info = language_info(lang);
  if (info == nullptr) return result;
  std::string source;
  try {
    source = decode_source(content, lang);
  } catch (const std::runtime_error&) {
    return result;
  }
  TSParser* parser = ts_parser_new();
  if (parser == nullptr) return result;
  ts_parser_set_language(parser, info->grammar(path));
  TSTree* tree = ts_parser_parse_string(parser, nullptr, source.data(),
                                        static_cast<uint32_t>(source.size()));
  if (tree == nullptr) {
    ts_parser_delete(parser);
    return result;
  }
  const TSNode root = ts_tree_root_node(tree);
  if (ts_node_is_error(root) || ts_node_has_error(root)) {
    ts_tree_delete(tree);
    ts_parser_delete(parser);
    return result;
  }
  std::vector<BodyCandidate> candidates;
  collect_body_candidates(root, source, candidates);
  for (const auto& fn : functions) {
    const unsigned int start = fn.row;
    const unsigned int end = fn.end_row;
    const BodyCandidate* best = nullptr;
    for (const auto& candidate : candidates) {
      if (candidate.start_row < start || candidate.end_row > end) continue;
      if (candidate.end_row == end) {
        if (best == nullptr || candidate.start_row < best->start_row)
          best = &candidate;
      } else if (best == nullptr) {
        best = &candidate;
      }
    }
    if (best != nullptr) result[{fn.name, fn.row}] = best->token;
  }
  ts_tree_delete(tree);
  ts_parser_delete(parser);
  return result;
}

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
    fs::path nearest;
    for (fs::path current = directory;;) {
      std::error_code ec;
      if (fs::exists(current / ".git", ec) && !ec) {
        nearest = std::move(current);
        break;
      }
      const fs::path parent = current.parent_path();
      if (parent.empty() || parent == current) break;
      current = parent;
    }
    if (nearest.empty()) return std::nullopt;
    const std::string key = nearest.string();
    auto cached = roots_.find(key);
    if (cached != roots_.end()) return cached->second;
    const auto out =
      run_git_in(nearest, {"rev-parse", "--show-toplevel"}, kGitRootTimeout);
    std::optional<fs::path> root;
    if (out.started && out.success) {
      const std::string value = trim_value(out.output);
      if (!value.empty()) {
        std::error_code ec;
        fs::path resolved = fs::canonical(fs::path(value), ec);
        if (ec) resolved = fs::path(value);
        root = std::move(resolved);
      }
    }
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
    const auto outer = tracking_outer(root);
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

  std::optional<std::pair<fs::path, std::string>> tracking_outer(
    const fs::path& root) {
    if (path_contains(root, invocation_)) return std::nullopt;
    const fs::path parent = root.parent_path();
    if (parent.empty() || parent == root) return std::nullopt;
    const auto outer = root_of(parent);
    if (!outer.has_value() || !path_contains(*outer, parent))
      return std::nullopt;
    const fs::path relative = root.lexically_relative(*outer);
    if (relative.empty() || relative.is_absolute()) return std::nullopt;
    auto first = relative.begin();
    if (first != relative.end() && *first == "..") return std::nullopt;
    const std::string path = to_slashes(relative.generic_string());
    if (!tracks_gitlink(path, *outer)) return std::nullopt;
    return std::make_pair(*outer, path);
  }

  fs::path invocation_;
  std::string git_ref_;
  std::map<std::string, std::optional<fs::path>> roots_;
  std::map<std::string, CommitResolution> commits_;
};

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

void append_entries_for_file(
  DiffReport& report, ComparedFile& compared,
  const std::map<std::string, unsigned int>& old_map,
  const std::map<std::string, unsigned int>& current_map) {
  compared.entry_start = report.entries.size();
  std::set<std::string> names;
  for (const auto& [name, value] : old_map) names.insert(name);
  for (const auto& [name, value] : current_map) names.insert(name);
  for (const auto& name : names) {
    DiffEntry entry;
    entry.file_path = compared.display_path;
    entry.func_name = name;
    auto old_it = old_map.find(name);
    if (old_it != old_map.end()) entry.old_complexity = old_it->second;
    auto new_it = current_map.find(name);
    if (new_it != current_map.end()) entry.new_complexity = new_it->second;
    report.entries.push_back(std::move(entry));
  }
  compared.entry_end = report.entries.size();
}

std::optional<std::string> read_file_string(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) return std::nullopt;
  return std::string((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
}

bool ci_starts_with(std::string_view text, std::size_t pos,
                    std::string_view word) {
  if (pos + word.size() > text.size()) return false;
  for (std::size_t i = 0; i < word.size(); ++i) {
    const auto a = static_cast<unsigned char>(text[pos + i]);
    const auto b = static_cast<unsigned char>(word[i]);
    if (std::tolower(a) != std::tolower(b)) return false;
  }
  return true;
}

bool marker_word_char(char c) {
  const auto u = static_cast<unsigned char>(c);
  return (u >= '0' && u <= '9') || (u >= 'A' && u <= 'Z') ||
         (u >= 'a' && u <= 'z') || u == '_' || u >= 0x80;
}

bool source_has_marker_text(const std::string& source) {
  for (std::size_t i = 0; i + 4 <= source.size(); ++i) {
    if (ci_starts_with(source, i, "ignore") ||
        ci_starts_with(source, i, "noqa"))
      return true;
  }
  return false;
}

std::string trim_end_whitespace(std::string value) {
  while (!value.empty() && static_cast<unsigned char>(value.back()) <= 0x20u)
    value.pop_back();
  return value;
}

std::string strip_markers_from_line(const std::string& line) {
  std::string out;
  out.reserve(line.size());
  std::size_t i = 0;
  while (i < line.size()) {
    if (line[i] != '#') {
      out.push_back(line[i++]);
      continue;
    }
    const std::size_t start = i;
    std::size_t pos = i + 1;
    auto skip_horizontal = [&]() {
      while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t'))
        ++pos;
    };
    skip_horizontal();
    bool matched = false;
    if (ci_starts_with(line, pos, "complexipy")) {
      pos += 10;
      skip_horizontal();
      if (pos < line.size() && line[pos] == ':') {
        ++pos;
        skip_horizontal();
        if (ci_starts_with(line, pos, "ignore")) {
          pos += 6;
          matched = pos >= line.size() || !marker_word_char(line[pos]);
        }
      }
    } else if (ci_starts_with(line, pos, "noqa")) {
      pos += 4;
      skip_horizontal();
      if (pos < line.size() && line[pos] == ':') {
        ++pos;
        skip_horizontal();
        if (ci_starts_with(line, pos, "complexipy")) {
          pos += 10;
          matched = pos >= line.size() || !marker_word_char(line[pos]);
        }
      }
    } else if (ci_starts_with(line, pos, "cognity")) {
      pos += 7;
      skip_horizontal();
      if (pos < line.size() && line[pos] == ':') {
        ++pos;
        skip_horizontal();
        if (ci_starts_with(line, pos, "ignore")) {
          pos += 6;
          matched = pos >= line.size() || !marker_word_char(line[pos]);
        }
      }
    }
    if (matched) {
      skip_horizontal();
      if (pos < line.size() && line[pos] == '[') {
        const std::size_t close = line.find(']', pos + 1);
        if (close != std::string::npos) pos = close + 1;
      }
      i = pos;
      continue;
    }
    out.push_back(line[start]);
    i = start + 1;
  }
  return trim_end_whitespace(std::move(out));
}

bool match_canonical_marker_word(std::string_view text, std::size_t& pos,
                                 std::string_view word) {
  if (!ci_starts_with(text, pos, word)) return false;
  const std::size_t end = pos + word.size();
  if (end < text.size() && marker_word_char(text[end])) return false;
  if (pos > 0 && marker_word_char(text[pos - 1])) return false;
  pos = end;
  return true;
}

bool comment_has_marker(std::string_view text) {
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (i > 0 && marker_word_char(text[i - 1])) continue;
    for (const std::string_view first : {"noqa", "cognity", "complexipy"}) {
      std::size_t pos = i;
      if (!match_canonical_marker_word(text, pos, first)) continue;
      while (pos < text.size() &&
             (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '\r'))
        ++pos;
      if (pos >= text.size() || text[pos] != ':') continue;
      ++pos;
      while (pos < text.size() &&
             (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '\r'))
        ++pos;
      const std::string_view second = first == "noqa"
                                        ? std::string_view("complexipy")
                                        : std::string_view("ignore");
      if (match_canonical_marker_word(text, pos, second)) return true;
    }
  }
  return false;
}

struct CommentRange {
  std::size_t start{0};
  std::size_t end{0};
};

std::vector<CommentRange> collect_comment_ranges(const std::string& content,
                                                 Language lang,
                                                 const std::string& path) {
  const LanguageInfo* info = language_info(lang);
  if (info == nullptr || content.size() > UINT32_MAX) return {};
  TSParser* parser = ts_parser_new();
  if (parser == nullptr) return {};
  ts_parser_set_language(parser, info->grammar(path));
  TSTree* tree = ts_parser_parse_string(parser, nullptr, content.data(),
                                        static_cast<uint32_t>(content.size()));
  if (tree == nullptr) {
    ts_parser_delete(parser);
    return {};
  }
  std::vector<CommentRange> ranges;
  std::vector<TSNode> stack{ts_tree_root_node(tree)};
  while (!stack.empty()) {
    const TSNode node = stack.back();
    stack.pop_back();
    if (std::string_view(ts_node_grammar_type(node)) == "comment") {
      ranges.push_back(CommentRange{.start = ts_node_start_byte(node),
                                    .end = ts_node_end_byte(node)});
      continue;
    }
    const uint32_t count = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < count; ++i)
      stack.push_back(ts_node_named_child(node, i));
  }
  ts_tree_delete(tree);
  ts_parser_delete(parser);
  return ranges;
}

std::vector<std::string> strip_language_markers(const std::string& content,
                                                Language lang,
                                                const std::string& path) {
  const auto ranges = collect_comment_ranges(content, lang, path);
  std::vector<bool> skip(content.size(), false);
  for (const auto& range : ranges) {
    const std::size_t start =
      std::min<std::size_t>(range.start, content.size());
    const std::size_t end = std::min<std::size_t>(range.end, content.size());
    if (start >= end) continue;
    const std::string_view text(content.data() + start, end - start);
    if (!comment_has_marker(text)) continue;
    for (std::size_t i = start; i < end; ++i) skip[i] = true;
  }
  std::vector<std::string> lines;
  std::size_t start = 0;
  while (start < content.size()) {
    const std::size_t newline = content.find('\n', start);
    const std::size_t end =
      newline == std::string::npos ? content.size() : newline;
    std::size_t content_end = end;
    if (content_end > start && content[content_end - 1] == '\r') --content_end;
    std::string line;
    line.reserve(content_end - start);
    for (std::size_t i = start; i < content_end; ++i)
      if (!skip[i]) line.push_back(content[i]);
    lines.push_back(trim_end_whitespace(std::move(line)));
    if (newline == std::string::npos) break;
    start = newline + 1;
  }
  return lines;
}

std::vector<std::string> split_source_lines(const std::string& content) {
  std::vector<std::string> lines;
  std::size_t start = 0;
  while (start < content.size()) {
    const std::size_t newline = content.find('\n', start);
    const std::size_t end =
      newline == std::string::npos ? content.size() : newline;
    std::string line = content.substr(start, end - start);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    lines.push_back(std::move(line));
    if (newline == std::string::npos) break;
    start = newline + 1;
  }
  return lines;
}

std::string function_text_without_markers(const std::vector<std::string>& lines,
                                          const FunctionComplexity& function) {
  if (lines.empty()) return {};
  const std::size_t first = std::min<std::size_t>(function.row, lines.size());
  std::size_t end = std::min<std::size_t>(
    static_cast<std::size_t>(function.end_row) + 1, lines.size());
  if (end <= first) end = std::min(first + 1, lines.size());
  std::string out;
  for (std::size_t i = first; i < end; ++i) {
    if (i > first) out.push_back('\n');
    out += lines[i];
  }
  return out;
}

struct HiddenFunction {
  std::string text;
  FunctionComplexity function;
};

struct MarkedFunctions {
  std::vector<HiddenFunction> hidden;
  std::set<std::pair<std::string, std::string>> visible;
};

MarkedFunctions marked_functions(const std::string& content, Language lang,
                                 const std::string& language_path) {
  MarkedFunctions result;
  if (!source_has_marker_text(content)) return result;
  auto unmarked = analyze_content(content, lang, language_path, true);
  auto marked = analyze_content(content, lang, language_path, false);
  if (!unmarked.parsed || !marked.parsed) return result;
  std::ranges::stable_sort(unmarked.functions, [](const FunctionComplexity& a,
                                                  const FunctionComplexity& b) {
    return a.row < b.row;
  });
  std::set<std::pair<std::string, unsigned int>> shown;
  for (const auto& fn : marked.functions) shown.insert({fn.name, fn.row});
  std::vector<std::string> lines = split_source_lines(content);
  if (lang == Language::Python) {
    for (auto& line : lines) line = strip_markers_from_line(line);
  } else {
    lines = strip_language_markers(content, lang, language_path);
  }
  for (const auto& fn : unmarked.functions) {
    const std::string text = function_text_without_markers(lines, fn);
    if (shown.contains({fn.name, fn.row}))
      result.visible.insert({fn.name, text});
    else
      result.hidden.push_back(HiddenFunction{.text = text, .function = fn});
  }
  return result;
}

std::string trim_copy(std::string value) {
  std::size_t begin = 0;
  while (begin < value.size() &&
         static_cast<unsigned char>(value[begin]) <= 0x20u)
    ++begin;
  std::size_t end = value.size();
  while (end > begin && static_cast<unsigned char>(value[end - 1]) <= 0x20u)
    --end;
  return value.substr(begin, end - begin);
}

std::size_t shared_lines(const std::string& left, const std::string& right) {
  std::map<std::string, std::size_t> counts;
  for (const auto& line : split_source_lines(left)) {
    const std::string trimmed = trim_copy(line);
    if (!trimmed.empty()) ++counts[trimmed];
  }
  std::size_t shared = 0;
  for (const auto& line : split_source_lines(right)) {
    const std::string trimmed = trim_copy(line);
    if (trimmed.empty()) continue;
    auto it = counts.find(trimmed);
    if (it != counts.end() && it->second > 0) {
      --it->second;
      ++shared;
    }
  }
  return shared;
}

std::set<std::size_t> pair_by_shared_lines(
  const std::vector<HiddenFunction>& functions,
  const std::vector<std::string>& candidates, std::size_t hidden_count) {
  struct Pair {
    std::size_t shared;
    bool visible_candidate;
    std::size_t function;
    std::size_t candidate;
  };
  std::vector<Pair> pairs;
  for (std::size_t function = 0; function < functions.size(); ++function) {
    for (std::size_t candidate = 0; candidate < candidates.size();
         ++candidate) {
      const std::size_t shared =
        shared_lines(functions[function].text, candidates[candidate]);
      if (shared > 0)
        pairs.push_back(Pair{.shared = shared,
                             .visible_candidate = candidate >= hidden_count,
                             .function = function,
                             .candidate = candidate});
    }
  }
  std::ranges::sort(pairs, [](const Pair& left, const Pair& right) {
    if (left.shared != right.shared) return left.shared > right.shared;
    if (left.visible_candidate != right.visible_candidate)
      return left.visible_candidate;
    if (left.function != right.function) return left.function < right.function;
    return left.candidate < right.candidate;
  });
  std::set<std::size_t> paired_functions;
  std::set<std::size_t> paired_candidates;
  for (const auto& pair : pairs) {
    if (!paired_functions.contains(pair.function) &&
        !paired_candidates.contains(pair.candidate)) {
      paired_functions.insert(pair.function);
      paired_candidates.insert(pair.candidate);
    }
  }
  return paired_candidates;
}

std::vector<IgnoredByChange> compute_ignored_by_change(
  const std::string& display_path,
  const std::optional<std::string>& old_content,
  const std::optional<std::string>& new_content, Language lang,
  const std::string& language_path) {
  std::vector<IgnoredByChange> result;
  if (!new_content.has_value()) return result;
  if (!source_has_marker_text(*new_content)) return result;
  MarkedFunctions at_ref;
  if (old_content.has_value())
    at_ref = marked_functions(*old_content, lang, language_path);
  std::map<std::string, std::vector<HiddenFunction>> at_ref_by_name;
  for (auto& hidden : at_ref.hidden)
    at_ref_by_name[hidden.function.name].push_back(std::move(hidden));
  const auto marked_now = marked_functions(*new_content, lang, language_path);
  std::map<std::string, std::vector<HiddenFunction>> now_by_name;
  for (const auto& hidden : marked_now.hidden)
    now_by_name[hidden.function.name].push_back(hidden);
  std::vector<FunctionComplexity> listed;
  for (auto& [name, hidden_now] : now_by_name) {
    auto ref_it = at_ref_by_name.find(name);
    std::vector<HiddenFunction> hidden_at_ref;
    if (ref_it != at_ref_by_name.end()) {
      hidden_at_ref = std::move(ref_it->second);
      at_ref_by_name.erase(ref_it);
    }
    std::vector<HiddenFunction> remaining;
    for (auto& hidden : hidden_now) {
      auto match = std::ranges::find_if(
        hidden_at_ref,
        [&](const HiddenFunction& other) { return other.text == hidden.text; });
      if (match != hidden_at_ref.end()) {
        hidden_at_ref.erase(match);
      } else {
        remaining.push_back(std::move(hidden));
      }
    }
    hidden_now = std::move(remaining);
    std::vector<std::string> unmarked_now;
    for (const auto& [visible_name, visible_text] : marked_now.visible) {
      if (visible_name != name) continue;
      if (at_ref.visible.contains({visible_name, visible_text})) continue;
      unmarked_now.push_back(visible_text);
    }
    std::ranges::sort(unmarked_now);
    std::vector<std::string> candidates;
    candidates.reserve(hidden_now.size() + unmarked_now.size());
    for (const auto& hidden : hidden_now) candidates.push_back(hidden.text);
    candidates.insert(candidates.end(), unmarked_now.begin(),
                      unmarked_now.end());
    const auto paired =
      pair_by_shared_lines(hidden_at_ref, candidates, hidden_now.size());
    for (std::size_t i = 0; i < hidden_now.size(); ++i)
      if (!paired.contains(i)) listed.push_back(hidden_now[i].function);
  }
  std::ranges::stable_sort(
    listed, [](const FunctionComplexity& a, const FunctionComplexity& b) {
      return a.row < b.row;
    });
  for (const auto& fn : listed) {
    result.push_back(IgnoredByChange{.file_path = display_path,
                                     .func_name = fn.name,
                                     .line_start = fn.row + 1,
                                     .complexity = fn.complexity});
  }
  return result;
}

bool is_ident_char(unsigned char c) {
  return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
         (c >= 'a' && c <= 'z') || c == '_' || c >= 0x80;
}

// Conservative guard for very long logical lines, whose deep parse trees
// must not be walked recursively. Matches the reference's safety fallback:
// such a file does not contribute function bodies to the gate comparison.
bool has_long_logical_line(const std::string& content) {
  constexpr std::size_t kLimit = 1024;
  std::size_t i = 0;
  while (i < content.size()) {
    std::size_t run = 0;
    while (i < content.size() && content[i] != '\n') {
      const auto c = static_cast<unsigned char>(content[i]);
      if (c == ' ' || c == '\t' || c == '\r') {
        ++i;
        continue;
      }
      if (c == '#') {
        while (i < content.size() && content[i] != '\n') ++i;
        break;
      }
      if (c == '\'' || c == '"') {
        const char quote = static_cast<char>(c);
        const bool triple = i + 2 < content.size() && content[i + 1] == quote &&
                            content[i + 2] == quote;
        if (++run > kLimit) return true;
        if (triple) {
          i += 3;
          while (i + 2 < content.size() &&
                 !(content[i] == quote && content[i + 1] == quote &&
                   content[i + 2] == quote))
            ++i;
          i = std::min(content.size(), i + 3);
        } else {
          ++i;
          bool escaped = false;
          while (i < content.size()) {
            const char ch = content[i++];
            if (ch == '\n') break;
            if (escaped) {
              escaped = false;
            } else if (ch == '\\') {
              escaped = true;
            } else if (ch == quote) {
              break;
            }
          }
        }
        continue;
      }
      if (is_ident_char(c)) {
        if (++run > kLimit) return true;
        while (i < content.size() &&
               is_ident_char(static_cast<unsigned char>(content[i])) &&
               content[i] != '\n')
          ++i;
        continue;
      }
      if (++run > kLimit) return true;
      ++i;
    }
    if (i < content.size() && content[i] == '\n') ++i;
  }
  return false;
}

struct BodyData {
  std::vector<std::optional<std::string>> entry_bodies;
  std::map<std::string, std::pair<std::size_t, std::size_t>> counts;
};

BodyData compute_bodies(const std::vector<ComparedFile>& compared_files,
                        const std::vector<DiffEntry>& entries,
                        unsigned int max_complexity_allowed) {
  BodyData data;
  data.entry_bodies.resize(entries.size());
  std::set<int> blocked_repositories;
  for (const auto& cf : compared_files) {
    if (!cf.new_content.has_value()) continue;
    if (cf.old_content.has_value() && *cf.old_content == *cf.new_content)
      continue;
    if (has_long_logical_line(*cf.new_content))
      blocked_repositories.insert(cf.repo_id);
  }
  auto touch_body = [&](const std::string& key, int side) -> std::size_t {
    auto& pair = data.counts[key];
    if (side == 0)
      pair.first++;
    else
      pair.second++;
    return 0;
  };
  auto key_with_repo = [](int repo, const std::string& token) {
    return std::to_string(repo) + "\x1e" + token;
  };
  for (const auto& cf : compared_files) {
    if (blocked_repositories.contains(cf.repo_id)) continue;
    BodyMap old_bodies;
    if (cf.old_content.has_value() && !has_long_logical_line(*cf.old_content)) {
      const std::string old_path = cf.old_path_for_language.empty()
                                     ? cf.display_path
                                     : cf.old_path_for_language;
      const Language old_lang = language_from_path(old_path);
      const auto old_all =
        analyze_content(*cf.old_content, old_lang, old_path, true);
      if (old_all.parsed) {
        old_bodies = extract_body_tokens(*cf.old_content, old_lang, old_path,
                                         old_all.functions);
        for (const auto& fn : old_all.functions) {
          auto body = old_bodies.find({fn.name, fn.row});
          if (body != old_bodies.end())
            touch_body(key_with_repo(cf.repo_id, body->second), 0);
        }
        if (!cf.old_visible.empty()) {
          const auto keys = identity::function_keys(cf.old_visible);
          for (std::size_t i = 0; i < cf.old_visible.size(); ++i) {
            auto body =
              old_bodies.find({cf.old_visible[i].name, cf.old_visible[i].row});
            if (body == old_bodies.end()) continue;
            for (std::size_t index = cf.entry_start; index < cf.entry_end;
                 ++index) {
              if (entries[index].func_name == keys[i] &&
                  entries[index].status() == DiffStatus::Removed) {
                data.entry_bodies[index] =
                  key_with_repo(cf.repo_id, body->second);
              }
            }
          }
        }
      }
    }
    if (cf.new_content.has_value() && !has_long_logical_line(*cf.new_content)) {
      const std::string new_path = cf.new_path_for_language.empty()
                                     ? cf.display_path
                                     : cf.new_path_for_language;
      const Language new_lang = language_from_path(new_path);
      const auto new_all =
        analyze_content(*cf.new_content, new_lang, new_path, true);
      if (new_all.parsed) {
        const auto new_bodies = extract_body_tokens(
          *cf.new_content, new_lang, new_path, new_all.functions);
        for (const auto& fn : new_all.functions) {
          auto body = new_bodies.find({fn.name, fn.row});
          if (body != new_bodies.end())
            touch_body(key_with_repo(cf.repo_id, body->second), 1);
        }
        if (!cf.new_visible.empty()) {
          const auto keys = identity::function_keys(cf.new_visible);
          for (std::size_t i = 0; i < cf.new_visible.size(); ++i) {
            auto body =
              new_bodies.find({cf.new_visible[i].name, cf.new_visible[i].row});
            if (body == new_bodies.end()) continue;
            if (cf.new_visible[i].complexity <= max_complexity_allowed)
              continue;
            for (std::size_t index = cf.entry_start; index < cf.entry_end;
                 ++index) {
              if (entries[index].func_name == keys[i] &&
                  entries[index].status() == DiffStatus::New) {
                data.entry_bodies[index] =
                  key_with_repo(cf.repo_id, body->second);
              }
            }
          }
        }
      }
    }
  }
  return data;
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

DiffResult compute_staged_diff(const std::vector<FileComplexity>& files,
                               const DiffOptions& options,
                               const Coverage& coverage,
                               const fs::path& invocation) {
  DiffResult result;
  result.git_ref = options.git_ref;
  result.enforce = options.enforce;
  result.label = options.git_ref + " (staged)";
  const auto root_opt = git_root(invocation);
  if (!root_opt.has_value()) {
    result.staged_unavailable = true;
    return result;
  }
  const fs::path& root = *root_opt;
  result.report_available = true;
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
  bool diff_ok = false;
  const auto changes = changed_files(options.git_ref, root, true, diff_ok);
  std::vector<ComparedFile> compared_files;
  if (diff_ok) {
    for (const auto& change : changes) {
      if (change.new_path.has_value()) {
        if (!change.new_regular) continue;
        const fs::path abs_new =
          canonical_or_lexical(root / fs::path(*change.new_path));
        if (!coverage.covers(abs_new)) continue;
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
          compared.old_content =
            git_blob(root, options.git_ref + ":" + *old_path);
        compared.new_content = git_blob(root, ":0:" + *change.new_path);
        if (compared.old_content.has_value()) {
          const Language old_lang =
            language_from_path(compared.old_path_for_language);
          auto old_visible =
            analyze_content(*compared.old_content, old_lang,
                            compared.old_path_for_language, false);
          compared.old_visible = std::move(old_visible.functions);
        }
        if (compared.new_content.has_value()) {
          const Language new_lang =
            language_from_path(compared.new_path_for_language);
          auto new_visible =
            analyze_content(*compared.new_content, new_lang,
                            compared.new_path_for_language, false);
          compared.new_visible = std::move(new_visible.functions);
        }
        auto old_map = keyed_complexities(compared.old_visible);
        const auto new_map = keyed_complexities(compared.new_visible);
        drop_marked(
          old_map, new_map,
          [&]() -> std::optional<std::map<std::string, unsigned int>> {
            if (!compared.new_content.has_value()) return std::nullopt;
            const Language new_lang =
              language_from_path(compared.new_path_for_language);
            auto unmarked =
              analyze_content(*compared.new_content, new_lang,
                              compared.new_path_for_language, true);
            if (!unmarked.parsed) return std::nullopt;
            return keyed_complexities(unmarked.functions);
          });
        append_entries_for_file(result.report, compared, old_map, new_map);
        const Language new_lang =
          language_from_path(compared.new_path_for_language);
        auto ignored = compute_ignored_by_change(
          display, compared.old_content, compared.new_content, new_lang,
          compared.new_path_for_language);
        result.report.ignored_by_change.insert(
          result.report.ignored_by_change.end(), ignored.begin(),
          ignored.end());
        compared_files.push_back(std::move(compared));
      } else if (change.old_path.has_value()) {
        if (!change.old_regular) continue;
        const fs::path abs_old =
          canonical_or_lexical(root / fs::path(*change.old_path));
        if (!coverage.covers(abs_old)) continue;
        const std::string display =
          selection_name(current_map, root, *change.old_path, invocation);
        ComparedFile compared;
        compared.repo_id = 0;
        compared.display_path = display;
        compared.old_path_for_language = *change.old_path;
        compared.new_path_for_language = *change.old_path;
        compared.old_path_from_root = *change.old_path;
        compared.old_content =
          git_blob(root, options.git_ref + ":" + *change.old_path);
        if (compared.old_content.has_value()) {
          const Language old_lang =
            language_from_path(compared.old_path_for_language);
          auto old_visible =
            analyze_content(*compared.old_content, old_lang,
                            compared.old_path_for_language, false);
          compared.old_visible = std::move(old_visible.functions);
        }
        const auto old_map = keyed_complexities(compared.old_visible);
        const std::map<std::string, unsigned int> empty_map;
        append_entries_for_file(result.report, compared, old_map, empty_map);
        compared_files.push_back(std::move(compared));
      }
    }
  }
  if (options.enforce) {
    const auto body_data = compute_bodies(compared_files, result.report.entries,
                                          options.max_complexity_allowed);
    result.verdicts =
      compute_verdicts(result.report.entries, options.max_complexity_allowed,
                       body_data.entry_bodies, body_data.counts);
    result.has_verdicts = true;
    result.diff_ok = true;
    for (const auto& verdict : result.verdicts)
      if (verdict.kind == VerdictKind::Fails) result.diff_ok = false;
  }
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

std::vector<Verdict> compute_verdicts(
  const std::vector<DiffEntry>& entries, unsigned int max_complexity_allowed,
  const std::vector<std::optional<std::string>>& entry_bodies,
  const std::map<std::string, std::pair<std::size_t, std::size_t>>&
    body_counts) {
  std::vector<Verdict> verdicts(entries.size());
  for (std::size_t i = 0; i < entries.size(); ++i) {
    const DiffStatus status = entries[i].status();
    if ((status == DiffStatus::Regressed || status == DiffStatus::New) &&
        entries[i].new_complexity.value_or(0) > max_complexity_allowed) {
      verdicts[i].kind = VerdictKind::Fails;
    }
  }
  struct Group {
    std::vector<std::size_t> added;
    std::vector<std::size_t> removed;
  };
  std::map<std::string, Group> groups;
  for (std::size_t i = 0; i < entries.size(); ++i) {
    if (i >= entry_bodies.size() || !entry_bodies[i].has_value()) continue;
    const std::string key = entry_bodies[i].value_or("");
    auto count_it = body_counts.find(key);
    if (count_it == body_counts.end()) continue;
    if (count_it->second.second > count_it->second.first) continue;
    const DiffStatus status = entries[i].status();
    if (status == DiffStatus::Removed) {
      groups[key].removed.push_back(i);
    } else if (status == DiffStatus::New &&
               verdicts[i].kind == VerdictKind::Fails) {
      groups[key].added.push_back(i);
    }
  }
  for (auto& [key, group] : groups) {
    (void)key;
    std::ranges::stable_sort(group.added, [&](std::size_t a, std::size_t b) {
      return entries[a].new_complexity.value_or(0) >
             entries[b].new_complexity.value_or(0);
    });
    for (std::size_t index : group.added) {
      const unsigned int complexity = entries[index].new_complexity.value_or(0);
      std::optional<std::size_t> partner_position;
      unsigned int partner_old = 0;
      for (std::size_t position = 0; position < group.removed.size();
           ++position) {
        const unsigned int old_complexity =
          entries[group.removed[position]].old_complexity.value_or(0);
        if (old_complexity < complexity) continue;
        if (!partner_position.has_value() || old_complexity < partner_old) {
          partner_position = position;
          partner_old = old_complexity;
        }
      }
      if (partner_position.has_value()) {
        const std::size_t removed_index = group.removed[*partner_position];
        verdicts[index].kind = VerdictKind::Replaces;
        verdicts[index].replaces_index = removed_index;
        group.removed.erase(group.removed.begin() +
                            static_cast<std::ptrdiff_t>(*partner_position));
      }
    }
  }
  return verdicts;
}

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

  struct GroupFile {
    std::size_t index{0};
    std::string path_from_root;
  };
  struct Group {
    fs::path root;
    std::string commit;
    std::vector<GroupFile> current_files;
  };
  std::vector<Group> groups;
  std::map<std::string, std::size_t> group_of_root;
  std::vector<Unresolved> unresolved;
  RepositoryLocator locator(invocation, options.git_ref);

  struct Pending {
    bool present{false};
    ComparedFile compared;
    std::map<std::string, unsigned int> old_map;
    std::map<std::string, unsigned int> current_map;
  };
  std::vector<Pending> pending(files.size());

  auto add_unresolved_pending = [&](std::size_t index, UnresolvedKind kind,
                                    std::string repository,
                                    std::string commit) {
    const auto& file = files[index];
    const fs::path absolute =
      canonical_or_lexical(invocation / fs::path(file.path));
    unresolved.push_back(Unresolved{.file_path = file.path,
                                    .kind = kind,
                                    .repository = std::move(repository),
                                    .commit = std::move(commit)});
    Pending item;
    item.present = true;
    item.compared.repo_id = -1000 - static_cast<int>(index);
    item.compared.display_path = file.path;
    item.compared.old_path_for_language = file.path;
    item.compared.new_path_for_language = file.path;
    item.compared.new_visible = file.functions;
    item.compared.new_content = read_file_string(absolute);
    item.current_map = keyed_complexities(file.functions);
    pending[index] = std::move(item);
  };

  for (std::size_t index = 0; index < files.size(); ++index) {
    const auto& file = files[index];
    const fs::path absolute =
      canonical_or_lexical(invocation / fs::path(file.path));
    const auto located = locator.locate(absolute);
    if (!located.ok) {
      add_unresolved_pending(index, located.kind, located.repository,
                             located.missing_commit);
      continue;
    }
    const fs::path& root = located.root;
    const std::string root_key = root.string();
    const fs::path relative = absolute.lexically_relative(root);
    if (relative.empty() || relative.is_absolute()) {
      add_unresolved_pending(index, UnresolvedKind::Outside, {}, {});
      continue;
    }
    auto first = relative.begin();
    if (first != relative.end() && *first == "..") {
      add_unresolved_pending(index, UnresolvedKind::Outside, {}, {});
      continue;
    }
    const std::string path_from_root = to_slashes(relative.generic_string());
    auto group_it = group_of_root.find(root_key);
    std::size_t group_id = 0;
    if (group_it == group_of_root.end()) {
      group_id = groups.size();
      group_of_root[root_key] = group_id;
      groups.push_back(
        Group{.root = root, .commit = located.commit, .current_files = {}});
    } else {
      group_id = group_it->second;
    }
    groups[group_id].current_files.push_back(
      GroupFile{.index = index, .path_from_root = path_from_root});
  }

  struct DeletedPending {
    ComparedFile compared;
    std::map<std::string, unsigned int> old_map;
  };
  std::vector<DeletedPending> deleted_pending;

  for (std::size_t group_index = 0; group_index < groups.size();
       ++group_index) {
    const auto& group = groups[group_index];
    std::map<std::string, std::string> current_names;
    for (const auto& item : group.current_files)
      current_names[item.path_from_root] = files[item.index].path;
    bool diff_ok = false;
    const auto changes =
      changed_files(group.commit, group.root, false, diff_ok);
    const bool old_missing_all = !diff_ok;
    std::map<std::string, const Change*> by_new;
    std::map<std::string, const Change*> by_old;
    for (const auto& change : changes) {
      if (change.new_path.has_value()) by_new[*change.new_path] = &change;
      if (change.old_path.has_value()) by_old[*change.old_path] = &change;
    }
    for (const auto& item : group.current_files) {
      const std::size_t index = item.index;
      const auto& file = files[index];
      const fs::path absolute =
        canonical_or_lexical(invocation / fs::path(file.path));
      std::optional<std::string> old_spec_path;
      if (!old_missing_all) {
        const Change* change = nullptr;
        auto new_it = by_new.find(item.path_from_root);
        if (new_it != by_new.end()) change = new_it->second;
        if (change == nullptr) {
          auto old_it = by_old.find(item.path_from_root);
          if (old_it != by_old.end()) change = old_it->second;
        }
        if (change != nullptr) {
          if (change->new_path.has_value() &&
              *change->new_path == item.path_from_root &&
              change->old_path.has_value() &&
              *change->old_path != item.path_from_root) {
            if (change->old_regular &&
                removed_display(current_names, group.root, *change->old_path,
                                coverage, invocation)
                  .has_value()) {
              old_spec_path = *change->old_path;
            }
          } else if (change->old_path.has_value() &&
                     *change->old_path == item.path_from_root) {
            if (change->old_regular) old_spec_path = item.path_from_root;
          } else if (change->old_path.has_value() && change->old_regular) {
            old_spec_path = *change->old_path;
          }
        } else {
          old_spec_path = item.path_from_root;
        }
      }
      Pending item_pending;
      item_pending.present = true;
      ComparedFile& compared = item_pending.compared;
      compared.repo_id = static_cast<int>(group_index);
      compared.display_path = file.path;
      compared.old_path_for_language =
        old_spec_path.value_or(item.path_from_root);
      compared.new_path_for_language = file.path;
      compared.old_path_from_root = old_spec_path.value_or("");
      if (old_spec_path.has_value())
        compared.old_content =
          git_blob(group.root, group.commit + ":" + *old_spec_path);
      compared.new_content = read_file_string(absolute);
      if (compared.old_content.has_value()) {
        const Language old_lang =
          language_from_path(compared.old_path_for_language);
        auto old_visible =
          analyze_content(*compared.old_content, old_lang,
                          compared.old_path_for_language, false);
        compared.old_visible = std::move(old_visible.functions);
      }
      compared.new_visible = file.functions;
      auto old_map = keyed_complexities(compared.old_visible);
      const auto current_map = keyed_complexities(file.functions);
      const Language new_lang = language_from_path(file.path);
      drop_marked(old_map, current_map,
                  [&]() -> std::optional<std::map<std::string, unsigned int>> {
                    if (!compared.new_content.has_value()) return std::nullopt;
                    auto unmarked = analyze_content(*compared.new_content,
                                                    new_lang, file.path, true);
                    if (!unmarked.parsed) return std::nullopt;
                    return keyed_complexities(unmarked.functions);
                  });
      item_pending.old_map = std::move(old_map);
      item_pending.current_map = current_map;
      if (compared.new_content.has_value() &&
          (!compared.old_content.has_value() ||
           *compared.old_content != *compared.new_content)) {
        compared.ignored =
          compute_ignored_by_change(file.path, compared.old_content,
                                    compared.new_content, new_lang, file.path);
      }
      pending[index] = std::move(item_pending);
    }
    for (const auto& change : changes) {
      if (change.new_path.has_value()) continue;
      if (!change.old_path.has_value() || !change.old_regular) continue;
      if (!selected_language(*change.old_path, options.languages)) continue;
      auto display = removed_display(current_names, group.root,
                                     *change.old_path, coverage, invocation);
      if (!display.has_value()) continue;
      DeletedPending item;
      ComparedFile& compared = item.compared;
      compared.repo_id = static_cast<int>(group_index);
      compared.display_path = *display;
      compared.old_path_for_language = *change.old_path;
      compared.new_path_for_language = *display;
      compared.old_path_from_root = *change.old_path;
      compared.old_content =
        git_blob(group.root, group.commit + ":" + *change.old_path);
      if (compared.old_content.has_value()) {
        const Language old_lang =
          language_from_path(compared.old_path_for_language);
        auto old_visible =
          analyze_content(*compared.old_content, old_lang,
                          compared.old_path_for_language, false);
        compared.old_visible = std::move(old_visible.functions);
      }
      item.old_map = keyed_complexities(compared.old_visible);
      deleted_pending.push_back(std::move(item));
    }
  }

  add_unresolved_warnings(result, unresolved, options.git_ref);

  std::vector<ComparedFile> compared_files;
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

  if (options.enforce) {
    const auto body_data = compute_bodies(compared_files, result.report.entries,
                                          options.max_complexity_allowed);
    result.verdicts =
      compute_verdicts(result.report.entries, options.max_complexity_allowed,
                       body_data.entry_bodies, body_data.counts);
    result.has_verdicts = true;
    result.diff_ok = true;
    for (const auto& verdict : result.verdicts)
      if (verdict.kind == VerdictKind::Fails) result.diff_ok = false;
  }
  return result;
}

namespace {

std::size_t display_width(const std::string& value) {
  std::size_t width = 0;
  for (std::size_t i = 0; i < value.size();) {
    const auto byte = static_cast<unsigned char>(value[i]);
    if (byte < 0x80u) {
      ++width;
      ++i;
    } else if ((byte & 0xe0u) == 0xc0u) {
      i += 2;
      ++width;
    } else if ((byte & 0xf0u) == 0xe0u) {
      i += 3;
      ++width;
    } else if ((byte & 0xf8u) == 0xf0u) {
      i += 4;
      ++width;
    } else {
      ++i;
      ++width;
    }
  }
  return width;
}

std::string pad_right(const std::string& value, std::size_t width) {
  const std::size_t current = display_width(value);
  if (current >= width) return value;
  return value + std::string(width - current, ' ');
}

std::string rule_line(const std::string& title) {
  constexpr std::size_t kWidth = 80;
  static constexpr std::string_view kDash = "\xE2\x94\x80";
  auto dashes = [&](std::size_t count) {
    std::string out;
    out.reserve(count * kDash.size());
    for (std::size_t i = 0; i < count; ++i) out += kDash;
    return out;
  };
  const std::size_t title_width = display_width(title);
  if (kWidth < 4) return dashes(kWidth);
  const std::size_t side =
    kWidth > title_width ? (kWidth - title_width) / 2 : 0;
  const std::size_t left = side > 0 ? side - 1 : 0;
  const std::size_t remaining =
    kWidth > left + title_width + 2 ? kWidth - left - title_width - 2 : 0;
  const std::size_t right = std::min(side + 1, remaining);
  std::string line = dashes(left) + " " + title + " " + dashes(right);
  if (display_width(line) < kWidth)
    line += std::string(kWidth - display_width(line), ' ');
  return line;
}

std::string format_delta(long long delta) {
  if (delta > 0) return "+" + std::to_string(delta);
  return std::to_string(delta);
}

std::string format_change(const DiffEntry& entry) {
  switch (entry.status()) {
    case DiffStatus::New:
      return std::to_string(entry.new_complexity.value_or(0)) + "  (new)";
    case DiffStatus::Removed:
      return std::to_string(entry.old_complexity.value_or(0)) + "  (removed)";
    case DiffStatus::Regressed:
    case DiffStatus::Improved:
      return std::to_string(entry.old_complexity.value_or(0)) + " \u2192 " +
             std::to_string(entry.new_complexity.value_or(0)) + "  (" +
             format_delta(entry.delta()) + ")";
    case DiffStatus::Unchanged:
      return std::to_string(entry.old_complexity.value_or(0)) + " \u2192 " +
             std::to_string(entry.new_complexity.value_or(0)) + "  (" +
             std::to_string(entry.delta()) + ")";
  }
  return {};
}

std::string_view status_text(DiffStatus status) {
  switch (status) {
    case DiffStatus::Regressed:
      return "REGRESSED";
    case DiffStatus::Improved:
      return "IMPROVED";
    case DiffStatus::New:
      return "NEW";
    case DiffStatus::Removed:
      return "REMOVED";
    case DiffStatus::Unchanged:
      return "UNCHANGED";
  }
  return {};
}

std::string entry_location(const DiffEntry& entry) {
  return report::escape_controls(entry.file_path) +
         "::" + report::escape_controls(entry.func_name);
}

std::string render_table(const std::vector<std::string>& headers,
                         const std::vector<std::vector<std::string>>& rows) {
  if (headers.empty()) return {};
  std::vector<std::size_t> widths(headers.size());
  for (std::size_t c = 0; c < headers.size(); ++c)
    widths[c] = display_width(headers[c]);
  for (const auto& row : rows) {
    for (std::size_t c = 0; c < headers.size() && c < row.size(); ++c)
      widths[c] = std::max(widths[c], display_width(row[c]));
  }
  auto border = [&](char edge, char join, char fill) {
    std::string out;
    out.push_back(edge);
    for (std::size_t c = 0; c < widths.size(); ++c) {
      if (c > 0) out.push_back(join);
      out.append(widths[c] + 2, fill);
    }
    out.push_back(edge);
    return out;
  };
  auto line = [&](const std::vector<std::string>& cells) {
    std::string out = "|";
    for (std::size_t c = 0; c < widths.size(); ++c) {
      out.push_back(' ');
      out += pad_right(c < cells.size() ? cells[c] : std::string(), widths[c]);
      out += " |";
    }
    return out;
  };
  std::string out = border('+', '+', '-') + "\n";
  out += line(headers) + "\n";
  const std::size_t total = widths.empty() ? 0 : [&]() {
    std::size_t sum = 0;
    for (auto width : widths) sum += width + 2;
    return sum + widths.size() - 1;
  }();
  out += "+" + std::string(total, '=') + "+\n";
  for (std::size_t r = 0; r < rows.size(); ++r) {
    out += line(rows[r]);
    out.push_back('\n');
    if (r + 1 < rows.size()) out += border('|', '+', '-') + "\n";
  }
  out += border('+', '+', '-');
  return out;
}

}  // namespace

std::string render_diff(const DiffResult& result) {
  std::string out;
  const auto& entries = result.report.entries;
  std::vector<std::size_t> changed;
  for (std::size_t i = 0; i < entries.size(); ++i)
    if (entries[i].status() != DiffStatus::Unchanged) changed.push_back(i);
  if (changed.empty()) {
    out = "No functions changed relative to " +
          report::escape_controls(result.label) + ".";
  } else {
    std::vector<std::string> notes(entries.size());
    if (result.has_verdicts && result.verdicts.size() == entries.size()) {
      for (std::size_t i = 0; i < result.verdicts.size(); ++i) {
        const auto& verdict = result.verdicts[i];
        if (verdict.kind == VerdictKind::Fails) {
          notes[i] = "FAILS";
        } else if (verdict.kind == VerdictKind::Replaces) {
          notes[i] =
            "replaces " + entry_location(entries[verdict.replaces_index]);
          notes[verdict.replaces_index] =
            "replaced by " + entry_location(entries[i]);
        }
      }
    }
    const bool with_gate = std::ranges::any_of(
      changed, [&](std::size_t index) { return !notes[index].empty(); });
    std::vector<std::string> headers = {"Status", "Location", "Change"};
    if (with_gate) headers.emplace_back("Gate");
    std::vector<std::vector<std::string>> rows;
    for (std::size_t index : changed) {
      const auto& entry = entries[index];
      std::vector<std::string> row = {std::string(status_text(entry.status())),
                                      entry_location(entry),
                                      format_change(entry)};
      if (with_gate) row.push_back(notes[index]);
      rows.push_back(std::move(row));
    }
    const std::string title =
      "Complexity diff (vs " + report::escape_controls(result.label) + ")";
    out = "\n" + rule_line(title) + "\n" + render_table(headers, rows) +
          "\n\nNet: ";
    const std::array<std::pair<DiffStatus, const char*>, 4> labels = {{
      {DiffStatus::Regressed, "regressed"},
      {DiffStatus::Improved, "improved"},
      {DiffStatus::New, "new"},
      {DiffStatus::Removed, "removed"},
    }};
    bool first = true;
    for (const auto& [status, label] : labels) {
      const auto count = std::count_if(
        changed.begin(), changed.end(),
        [&](std::size_t index) { return entries[index].status() == status; });
      if (count == 0) continue;
      if (!first) out += ", ";
      first = false;
      out += std::to_string(count) + " " + label;
    }
    if (first) out += "no changes";
    if (result.has_verdicts) {
      const auto failures = static_cast<std::size_t>(
        std::count_if(result.verdicts.begin(), result.verdicts.end(),
                      [](const Verdict& verdict) {
                        return verdict.kind == VerdictKind::Fails;
                      }));
      if (failures == 0) {
        out += "\nGate: no function fails the gate.";
      } else if (failures == 1) {
        out +=
          "\nGate: 1 function fails: REGRESSED or NEW above the "
          "threshold.";
      } else {
        out += "\nGate: " + std::to_string(failures) +
               " functions fail: REGRESSED or NEW above the threshold.";
      }
    }
  }
  if (!result.report.ignored_by_change.empty()) {
    if (!out.empty()) out.push_back('\n');
    out += "Hidden by an ignore comment now and not at " +
           report::escape_controls(result.git_ref) +
           " (the gate does not count these):";
    for (const auto& function : result.report.ignored_by_change) {
      out += "\n  " + report::escape_controls(function.file_path) + ":" +
             std::to_string(function.line_start) + " " +
             report::escape_controls(function.func_name) + " " +
             std::to_string(function.complexity);
    }
  }
  return out;
}
