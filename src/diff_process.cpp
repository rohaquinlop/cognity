#include "../include/diff_internal.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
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

namespace diff_detail {

void append_pipe_bytes(std::string& target, const char* data, std::size_t bytes,
                       std::size_t limit, bool& overflow) {
  if (target.size() >= limit) {
    overflow = true;
    return;
  }
  const std::size_t take = std::min(bytes, limit - target.size());
  target.append(data, take);
  if (take < bytes) overflow = true;
}

#ifndef _WIN32
bool set_nonblocking(int fd) {
  const int flags = fcntl(fd, F_GETFL, 0);
  if (flags < 0) return false;
  const int updated = static_cast<int>(static_cast<unsigned int>(flags) |
                                       static_cast<unsigned int>(O_NONBLOCK));
  return fcntl(fd, F_SETFL, updated) == 0;
}

void close_pipe(std::array<int, 2>& fds) {
  if (fds[0] >= 0) (void)close(fds[0]);
  if (fds[1] >= 0) (void)close(fds[1]);
  fds[0] = -1;
  fds[1] = -1;
}

std::vector<std::string> make_posix_storage(
  const std::string& program, const std::vector<std::string>& args) {
  std::vector<std::string> storage;
  storage.reserve(args.size() + 1);
  storage.push_back(program);
  storage.insert(storage.end(), args.begin(), args.end());
  return storage;
}

std::vector<char*> make_posix_argv(std::vector<std::string>& storage) {
  std::vector<char*> argv;
  argv.reserve(storage.size() + 1);
  for (auto& value : storage) argv.push_back(value.data());
  argv.push_back(nullptr);
  return argv;
}

[[noreturn]] void exec_posix_child(const std::string& program,
                                   char* const* argv, int devnull,
                                   const std::array<int, 2>& out_pipe,
                                   const std::array<int, 2>& err_pipe) {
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
  execvp(program.c_str(), argv);
  _exit(127);
}

void cleanup_posix_start(int devnull, std::array<int, 2>& out_pipe,
                         std::array<int, 2>& err_pipe) {
  if (devnull >= 0) (void)close(devnull);
  close_pipe(out_pipe);
  close_pipe(err_pipe);
}

pid_t start_posix_process(const std::string& program,
                          const std::vector<std::string>& args,
                          std::array<int, 2>& out_pipe,
                          std::array<int, 2>& err_pipe, int& devnull) {
  out_pipe = {-1, -1};
  err_pipe = {-1, -1};
  devnull = -1;
  if (pipe(out_pipe.data()) != 0) return -1;
  if (pipe(err_pipe.data()) != 0) {
    close_pipe(out_pipe);
    return -1;
  }
  devnull = open("/dev/null", O_RDONLY);
  auto storage = make_posix_storage(program, args);
  auto argv = make_posix_argv(storage);
  const pid_t pid = fork();
  if (pid < 0) {
    cleanup_posix_start(devnull, out_pipe, err_pipe);
    return pid;
  }
  if (pid == 0)
    exec_posix_child(program, argv.data(), devnull, out_pipe, err_pipe);
  (void)close(out_pipe[1]);
  out_pipe[1] = -1;
  (void)close(err_pipe[1]);
  err_pipe[1] = -1;
  if (devnull >= 0) (void)close(devnull);
  return pid;
}

bool is_would_block(int error) {
  return error == EAGAIN || error == EWOULDBLOCK;
}

enum class PipeReadResult : std::uint8_t { Continue, Stop, Closed };

PipeReadResult classify_posix_read(ssize_t count) {
  if (count > 0) return PipeReadResult::Continue;
  if (count == 0) return PipeReadResult::Closed;
  if (errno == EINTR) return PipeReadResult::Continue;
  if (is_would_block(errno)) return PipeReadResult::Stop;
  return PipeReadResult::Closed;
}

bool append_pipe_bytes_checked(std::string& target, const char* data,
                               std::size_t bytes, std::size_t limit,
                               bool& overflow, bool stop_on_overflow) {
  append_pipe_bytes(target, data, bytes, limit, overflow);
  return overflow && stop_on_overflow;
}

bool read_posix_pipe_step(int fd, char* buffer, std::size_t size,
                          std::string& target, std::size_t limit,
                          bool& overflow, bool stop_on_overflow, bool& open,
                          std::chrono::steady_clock::time_point deadline) {
  if (std::chrono::steady_clock::now() >= deadline) return false;
  const ssize_t count = read(fd, buffer, size);
  const PipeReadResult kind = classify_posix_read(count);
  if (kind == PipeReadResult::Closed) {
    open = false;
    return false;
  }
  if (kind == PipeReadResult::Stop) return false;
  if (count > 0 &&
      append_pipe_bytes_checked(target, buffer, static_cast<std::size_t>(count),
                                limit, overflow, stop_on_overflow))
    return false;
  return true;
}

void read_posix_pipe(int fd, bool& open, std::string& target, std::size_t limit,
                     bool& overflow, bool stop_on_overflow,
                     std::chrono::steady_clock::time_point deadline) {
  std::array<char, 8192> buffer{};
  while (open) {
    if (!read_posix_pipe_step(fd, buffer.data(), buffer.size(), target, limit,
                              overflow, stop_on_overflow, open, deadline))
      return;
  }
}

struct PosixPollState {
  std::array<pollfd, 2> fds{};
  int count{0};
  int out_index{-1};
  int err_index{-1};
};

PosixPollState build_posix_poll_state(bool out_open, bool err_open,
                                      const std::array<int, 2>& out_pipe,
                                      const std::array<int, 2>& err_pipe) {
  PosixPollState state;
  if (out_open) {
    state.out_index = state.count;
    state.fds[state.count++] = pollfd{.fd = out_pipe[0], .events = POLLIN};
  }
  if (err_open) {
    state.err_index = state.count;
    state.fds[state.count++] = pollfd{.fd = err_pipe[0], .events = POLLIN};
  }
  return state;
}

int compute_posix_poll_ms(bool reaped,
                          std::chrono::steady_clock::time_point deadline) {
  if (reaped) return 10;
  const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                           deadline - std::chrono::steady_clock::now())
                           .count();
  if (remaining <= 0) return 0;
  return static_cast<int>(std::min<long long>(remaining, 10));
}

void drain_posix_pipes(const PosixPollState& state, ProcessOutput& result,
                       const std::array<int, 2>& out_pipe,
                       const std::array<int, 2>& err_pipe, bool& out_open,
                       bool& err_open, bool& error_overflow,
                       std::size_t max_output,
                       std::chrono::steady_clock::time_point deadline) {
  const auto events = static_cast<unsigned int>(POLLIN | POLLHUP | POLLERR);
  if (state.out_index >= 0 &&
      (static_cast<unsigned int>(state.fds[state.out_index].revents) &
       events) != 0)
    read_posix_pipe(out_pipe[0], out_open, result.output, max_output,
                    result.output_too_large, true, deadline);
  if (state.err_index >= 0 &&
      (static_cast<unsigned int>(state.fds[state.err_index].revents) &
       events) != 0)
    read_posix_pipe(err_pipe[0], err_open, result.error_output,
                    std::min<std::size_t>(max_output, kMaxErrorOutputBytes),
                    error_overflow, false, deadline);
}

void poll_posix_once(PosixPollState& state, int poll_ms, ProcessOutput& result,
                     const std::array<int, 2>& out_pipe,
                     const std::array<int, 2>& err_pipe, bool& out_open,
                     bool& err_open, bool& error_overflow,
                     std::size_t max_output,
                     std::chrono::steady_clock::time_point deadline) {
  if (state.count > 0) {
    const int ready =
      poll(state.fds.data(), static_cast<nfds_t>(state.count), poll_ms);
    if (ready > 0)
      drain_posix_pipes(state, result, out_pipe, err_pipe, out_open, err_open,
                        error_overflow, max_output, deadline);
    return;
  }
  (void)poll(nullptr, 0, poll_ms);
}

void update_posix_child(pid_t pid, int& status, bool& reaped,
                        bool& status_valid) {
  const pid_t waited = waitpid(pid, &status, WNOHANG);
  if (waited == pid) {
    reaped = true;
    return;
  }
  if (waited < 0 && errno != EINTR) {
    reaped = true;
    status_valid = false;
  }
}

void terminate_posix_child(pid_t pid, int& status) {
  (void)kill(pid, SIGKILL);
  while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
  }
}

bool handle_posix_timeout(pid_t pid, int& status, bool reaped,
                          ProcessOutput& result,
                          std::chrono::steady_clock::time_point deadline) {
  if (std::chrono::steady_clock::now() < deadline) return false;
  result.timed_out = true;
  if (!reaped) terminate_posix_child(pid, status);
  return true;
}

bool stop_posix_output_overflow(pid_t pid, int& status, bool reaped,
                                const ProcessOutput& result) {
  if (!result.output_too_large) return false;
  if (!reaped) terminate_posix_child(pid, status);
  return true;
}

struct PosixLoopState {
  pid_t pid{0};
  int status{0};
  std::array<int, 2> out_pipe{-1, -1};
  std::array<int, 2> err_pipe{-1, -1};
  bool out_open{true};
  bool err_open{true};
  bool reaped{false};
  bool status_valid{true};
  bool error_overflow{false};
  std::size_t max_output{0};
  std::chrono::steady_clock::time_point deadline{};
};

bool posix_loop_should_stop(PosixLoopState& state, ProcessOutput& result) {
  if (!state.reaped)
    update_posix_child(state.pid, state.status, state.reaped,
                       state.status_valid);
  if (!state.out_open && !state.err_open && state.reaped) return true;
  if (handle_posix_timeout(state.pid, state.status, state.reaped, result,
                           state.deadline))
    return true;
  const int poll_ms = compute_posix_poll_ms(state.reaped, state.deadline);
  PosixPollState poll_state = build_posix_poll_state(
    state.out_open, state.err_open, state.out_pipe, state.err_pipe);
  poll_posix_once(poll_state, poll_ms, result, state.out_pipe, state.err_pipe,
                  state.out_open, state.err_open, state.error_overflow,
                  state.max_output, state.deadline);
  return stop_posix_output_overflow(state.pid, state.status, state.reaped,
                                    result);
}

ProcessOutput run_process_posix(const std::string& program,
                                const std::vector<std::string>& args,
                                std::chrono::milliseconds timeout,
                                std::size_t max_output) {
  ProcessOutput result;
  PosixLoopState state;
  int devnull = -1;
  state.pid =
    start_posix_process(program, args, state.out_pipe, state.err_pipe, devnull);
  if (state.pid < 0) return result;
  result.started = true;
  (void)set_nonblocking(state.out_pipe[0]);
  (void)set_nonblocking(state.err_pipe[0]);
  state.max_output = max_output;
  state.deadline = std::chrono::steady_clock::now() + timeout;
  while (true) {
    if (posix_loop_should_stop(state, result)) break;
  }
  close_pipe(state.out_pipe);
  close_pipe(state.err_pipe);
  result.success = state.reaped && state.status_valid && !result.timed_out &&
                   !result.output_too_large && WIFEXITED(state.status) &&
                   WEXITSTATUS(state.status) == 0;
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

bool windows_arg_needs_quotes(const std::wstring& wide) {
  if (wide.empty()) return true;
  for (const wchar_t c : wide) {
    if (c == L' ' || c == L'\t' || c == L'"') return true;
  }
  return false;
}

void append_quoted_windows_arg(std::wstring& line, const std::wstring& wide) {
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

void append_windows_arg(std::wstring& line, const std::string& value) {
  const std::wstring wide = utf8_to_wide(value);
  if (!line.empty()) line.push_back(L' ');
  if (!windows_arg_needs_quotes(wide)) {
    line += wide;
    return;
  }
  append_quoted_windows_arg(line, wide);
}

void close_windows_handle(HANDLE& handle) {
  if (handle != nullptr && handle != INVALID_HANDLE_VALUE)
    (void)CloseHandle(handle);
  handle = nullptr;
}

bool open_windows_pipes(HANDLE& out_read, HANDLE& out_write, HANDLE& err_read,
                        HANDLE& err_write) {
  SECURITY_ATTRIBUTES security{};
  security.nLength = sizeof(security);
  security.bInheritHandle = TRUE;
  if (!CreatePipe(&out_read, &out_write, &security, 0)) return false;
  if (!SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0)) {
    close_windows_handle(out_read);
    close_windows_handle(out_write);
    return false;
  }
  if (!CreatePipe(&err_read, &err_write, &security, 0)) {
    close_windows_handle(out_read);
    close_windows_handle(out_write);
    return false;
  }
  if (!SetHandleInformation(err_read, HANDLE_FLAG_INHERIT, 0)) {
    close_windows_handle(out_read);
    close_windows_handle(out_write);
    close_windows_handle(err_read);
    close_windows_handle(err_write);
    return false;
  }
  return true;
}

bool open_windows_process_resources(HANDLE& out_read, HANDLE& out_write,
                                    HANDLE& err_read, HANDLE& err_write,
                                    HANDLE& null_input) {
  if (!open_windows_pipes(out_read, out_write, err_read, err_write))
    return false;
  SECURITY_ATTRIBUTES security{};
  security.nLength = sizeof(security);
  security.bInheritHandle = TRUE;
  null_input =
    CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (null_input == INVALID_HANDLE_VALUE) {
    close_windows_handle(out_read);
    close_windows_handle(out_write);
    close_windows_handle(err_read);
    close_windows_handle(err_write);
    return false;
  }
  return true;
}

std::wstring windows_command_line(const std::string& program,
                                  const std::vector<std::string>& args) {
  std::wstring command_line;
  append_windows_arg(command_line, program);
  for (const auto& arg : args) append_windows_arg(command_line, arg);
  return command_line;
}

bool launch_windows_process(const std::string& program,
                            const std::vector<std::string>& args,
                            HANDLE null_input, HANDLE out_write,
                            HANDLE err_write, PROCESS_INFORMATION& process) {
  const std::wstring command_line = windows_command_line(program, args);
  std::vector<wchar_t> mutable_command(command_line.begin(),
                                       command_line.end());
  mutable_command.push_back(L'\0');
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  startup.dwFlags = STARTF_USESTDHANDLES;
  startup.hStdInput = null_input;
  startup.hStdOutput = out_write;
  startup.hStdError = err_write;
  process = PROCESS_INFORMATION{};
  return CreateProcessW(nullptr, mutable_command.data(), nullptr, nullptr, TRUE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &startup,
                        &process) != 0;
}

enum class WindowsPipePeek : std::uint8_t { Data, Empty, Closed };

WindowsPipePeek peek_windows_pipe(HANDLE handle, bool process_done,
                                  DWORD& available) {
  available = 0;
  if (!PeekNamedPipe(handle, nullptr, 0, nullptr, &available, nullptr))
    return WindowsPipePeek::Closed;
  if (available != 0) return WindowsPipePeek::Data;
  return process_done ? WindowsPipePeek::Closed : WindowsPipePeek::Empty;
}

bool read_windows_pipe_step(HANDLE handle, std::string& target,
                            std::size_t limit, bool& overflow,
                            bool stop_on_overflow, bool process_done,
                            bool& open,
                            std::chrono::steady_clock::time_point deadline) {
  if (std::chrono::steady_clock::now() >= deadline) return false;
  DWORD available = 0;
  const WindowsPipePeek status =
    peek_windows_pipe(handle, process_done, available);
  if (status == WindowsPipePeek::Closed) {
    open = false;
    return false;
  }
  if (status == WindowsPipePeek::Empty) return false;
  char buffer[8192];
  const DWORD want =
    std::min<DWORD>(available, static_cast<DWORD>(sizeof(buffer)));
  DWORD read_count = 0;
  if (!ReadFile(handle, buffer, want, &read_count, nullptr) ||
      read_count == 0) {
    open = false;
    return false;
  }
  append_pipe_bytes(target, buffer, static_cast<std::size_t>(read_count), limit,
                    overflow);
  return !(overflow && stop_on_overflow);
}

void read_windows_pipe(HANDLE handle, bool& open, std::string& target,
                       std::size_t limit, bool& overflow, bool stop_on_overflow,
                       bool process_done,
                       std::chrono::steady_clock::time_point deadline) {
  while (open) {
    if (!read_windows_pipe_step(handle, target, limit, overflow,
                                stop_on_overflow, process_done, open, deadline))
      return;
  }
}

void terminate_windows_process(PROCESS_INFORMATION& process, DWORD& exit_code) {
  (void)TerminateProcess(process.hProcess, 1);
  (void)WaitForSingleObject(process.hProcess, INFINITE);
  (void)GetExitCodeProcess(process.hProcess, &exit_code);
}

void poll_windows_child(HANDLE process_handle, bool& process_done,
                        bool& status_valid, DWORD& exit_code) {
  const DWORD waited = WaitForSingleObject(process_handle, 10);
  if (waited == WAIT_OBJECT_0) {
    process_done = true;
    (void)GetExitCodeProcess(process_handle, &exit_code);
    return;
  }
  if (waited == WAIT_FAILED) {
    process_done = true;
    status_valid = false;
  }
}

bool advance_windows_process(PROCESS_INFORMATION& process, bool& process_done,
                             bool& status_valid, DWORD& exit_code, bool expired,
                             ProcessOutput& result) {
  if (!process_done) {
    if (expired) {
      result.timed_out = true;
      terminate_windows_process(process, exit_code);
      process_done = true;
      return false;
    }
    poll_windows_child(process.hProcess, process_done, status_valid, exit_code);
    return false;
  }
  if (!expired) return false;
  result.timed_out = true;
  return true;
}

bool stop_windows_output_overflow(PROCESS_INFORMATION& process,
                                  bool& process_done, DWORD& exit_code,
                                  const ProcessOutput& result) {
  if (!result.output_too_large) return false;
  if (!process_done) {
    terminate_windows_process(process, exit_code);
    process_done = true;
  }
  return true;
}

struct WindowsLoopState {
  HANDLE out_read{nullptr};
  HANDLE err_read{nullptr};
  PROCESS_INFORMATION process{};
  DWORD exit_code{0};
  bool out_open{true};
  bool err_open{true};
  bool process_done{false};
  bool status_valid{true};
  bool error_overflow{false};
  std::size_t max_output{0};
  std::chrono::steady_clock::time_point deadline{};
};

bool windows_process_iteration(WindowsLoopState& state, ProcessOutput& result) {
  const bool expired = std::chrono::steady_clock::now() >= state.deadline;
  if (advance_windows_process(state.process, state.process_done,
                              state.status_valid, state.exit_code, expired,
                              result))
    return true;
  read_windows_pipe(state.out_read, state.out_open, result.output,
                    state.max_output, result.output_too_large, true,
                    state.process_done, state.deadline);
  read_windows_pipe(
    state.err_read, state.err_open, result.error_output,
    std::min<std::size_t>(state.max_output, kMaxErrorOutputBytes),
    state.error_overflow, false, state.process_done, state.deadline);
  return stop_windows_output_overflow(state.process, state.process_done,
                                      state.exit_code, result);
}

ProcessOutput run_process_windows(const std::string& program,
                                  const std::vector<std::string>& args,
                                  std::chrono::milliseconds timeout,
                                  std::size_t max_output) {
  ProcessOutput result;
  HANDLE out_write = nullptr;
  HANDLE err_write = nullptr;
  HANDLE null_input = nullptr;
  WindowsLoopState state;
  if (!open_windows_process_resources(state.out_read, out_write, state.err_read,
                                      err_write, null_input))
    return result;
  const bool created = launch_windows_process(
    program, args, null_input, out_write, err_write, state.process);
  close_windows_handle(out_write);
  close_windows_handle(err_write);
  close_windows_handle(null_input);
  if (!created) {
    close_windows_handle(state.out_read);
    close_windows_handle(state.err_read);
    return result;
  }
  result.started = true;
  close_windows_handle(state.process.hThread);
  state.max_output = max_output;
  state.deadline = std::chrono::steady_clock::now() + timeout;
  while (!state.process_done || state.out_open || state.err_open) {
    if (windows_process_iteration(state, result)) break;
  }
  close_windows_handle(state.out_read);
  close_windows_handle(state.err_read);
  close_windows_handle(state.process.hProcess);
  result.success = state.status_valid && !result.timed_out &&
                   !result.output_too_large && state.process_done &&
                   state.exit_code == 0;
  return result;
}
#endif

ProcessOutput run_process(const std::string& program,
                          const std::vector<std::string>& args,
                          std::chrono::milliseconds timeout,
                          std::size_t max_output) {
#ifdef _WIN32
  return run_process_windows(program, args, timeout, max_output);
#else
  return run_process_posix(program, args, timeout, max_output);
#endif
}

ProcessOutput run_git(const fs::path& root,
                      const std::vector<std::string>& args,
                      std::chrono::milliseconds timeout) {
  std::vector<std::string> full;
  full.reserve(args.size() + 2);
  full.emplace_back("-C");
  full.push_back(path_argument(root));
  full.insert(full.end(), args.begin(), args.end());
  return run_process("git", full, timeout);
}

ProcessOutput run_git_in(const fs::path& directory,
                         const std::vector<std::string>& args,
                         std::chrono::milliseconds timeout) {
  std::vector<std::string> full;
  full.reserve(args.size() + 2);
  full.emplace_back("-C");
  full.push_back(path_argument(directory));
  full.insert(full.end(), args.begin(), args.end());
  return run_process("git", full, timeout);
}

}  // namespace diff_detail
