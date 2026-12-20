// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#include "basalt_pipe.h"

#include "basalt_config.h"
#include "util/logging.h"

#include <poll.h>
#include <signal.h>
#include <cerrno>
#include <cstring>
#include <sys/resource.h>

namespace {

constexpr int kPollSliceMs = 20;
constexpr size_t kReadChunk = 4096;

// Raise RLIMIT_MEMLOCK so the child can lock large tables without falling
// back to disk page faults. Best-effort: failure is logged, not fatal.
void raise_memlock_limit() {
  struct rlimit rl;
  if (getrlimit(RLIMIT_MEMLOCK, &rl) != 0) {
    return;
  }
  rl.rlim_cur = RLIM_INFINITY;
  rl.rlim_max = RLIM_INFINITY;
  if (setrlimit(RLIMIT_MEMLOCK, &rl) != 0) {
    log_write(LEVEL_DEBUG, "basalt", "setrlimit(RLIMIT_MEMLOCK) failed: %s",
              strerror(errno));
    return;
  }
  log_write(LEVEL_DEBUG, "basalt", "RLIMIT_MEMLOCK set to unlimited");
}

// Close every descriptor in `fds` and reset the entries to -1.
void close_fds(int *fds, size_t count) {
  for (size_t i = 0; i < count; i++) {
    if (fds[i] >= 0) {
      ::close(fds[i]);
      fds[i] = -1;
    }
  }
}

} // namespace

// ---------------------------------------------------------------------------
// BasaltPipe - move operations
// ---------------------------------------------------------------------------
BasaltPipe::BasaltPipe(BasaltPipe &&other) noexcept
  : _pid(other._pid)
  , _stdin_fd(other._stdin_fd)
  , _stdout_fd(other._stdout_fd)
  , _stderr_fd(other._stderr_fd)
  , _exit_code(other._exit_code)
  , _reaped(other._reaped)
  , _error(std::move(other._error))
  , _readahead(std::move(other._readahead)) {
  other._pid = -1;
  other._stdin_fd = -1;
  other._stdout_fd = -1;
  other._stderr_fd = -1;
  other._exit_code = -1;
  other._reaped = true;
}

BasaltPipe &BasaltPipe::operator=(BasaltPipe &&other) noexcept {
  if (this != &other) {
    close_all();
    _pid = other._pid;
    _stdin_fd = other._stdin_fd;
    _stdout_fd = other._stdout_fd;
    _stderr_fd = other._stderr_fd;
    _exit_code = other._exit_code;
    _reaped = other._reaped;
    _error = std::move(other._error);
    _readahead = std::move(other._readahead);
    other._pid = -1;
    other._stdin_fd = -1;
    other._stdout_fd = -1;
    other._stderr_fd = -1;
    other._exit_code = -1;
    other._reaped = true;
  }
  return *this;
}

// ---------------------------------------------------------------------------
// BasaltPipe - lifecycle
// ---------------------------------------------------------------------------
bool BasaltPipe::spawn(const std::vector<std::string> &argv) {
  return spawn_impl(argv);
}

bool BasaltPipe::spawn_cmd(const std::string &cmd) {
  return spawn_impl(basalt_split_args(cmd));
}

bool BasaltPipe::spawn_impl(const std::vector<std::string> &argv) {
  if (argv.empty()) {
    set_error("spawn: argv is empty");
    return false;
  }
  if (_pid >= 0) {
    set_error("spawn: a child is already running");
    return false;
  }
  int pipes[6] = {-1, -1, -1, -1, -1, -1};
  if (::pipe(&pipes[0]) != 0 || ::pipe(&pipes[2]) != 0 || ::pipe(&pipes[4]) != 0) {
    close_fds(pipes, 6);
    set_error(std::string("pipe() failed: ") + strerror(errno));
    return false;
  }
  raise_memlock_limit();
  pid_t pid = ::fork();
  if (pid < 0) {
    close_fds(pipes, 6);
    set_error(std::string("fork() failed: ") + strerror(errno));
    return false;
  }
  if (pid == 0) {
    // --- child: wire the pipes to the standard streams, then exec ---
    ::close(pipes[1]);
    ::close(pipes[2]);
    ::close(pipes[4]);
    ::dup2(pipes[0], STDIN_FILENO);
    ::dup2(pipes[3], STDOUT_FILENO);
    ::dup2(pipes[5], STDERR_FILENO);
    ::close(pipes[0]);
    ::close(pipes[3]);
    ::close(pipes[5]);
    std::vector<std::string> args = argv;
    std::vector<char *> raw;
    raw.reserve(args.size() + 1);
    for (auto &a : args) {
      raw.push_back(&a[0]);
    }
    raw.push_back(nullptr);
    ::execvp(raw[0], raw.data());
    std::fprintf(stderr, "basalt_pipe: execvp(%s) failed: %s\n", raw[0],
                 strerror(errno));
    ::_exit(127);
  }
  // --- parent ---
  ::close(pipes[0]);
  ::close(pipes[3]);
  ::close(pipes[5]);
  _pid = pid;
  _stdin_fd = pipes[1];
  _stdout_fd = pipes[2];
  _stderr_fd = pipes[4];
  _reaped = false;
  _exit_code = -1;
  _error.clear();
  return true;
}

bool BasaltPipe::alive() const {
  if (_pid < 0 || _reaped) {
    return false;
  }
  return ::kill(_pid, 0) == 0;
}

void BasaltPipe::kill(int timeout_ms) {
  if (_pid < 0 || _reaped) {
    return;
  }
  ::kill(_pid, SIGTERM);
  int elapsed = 0;
  while (elapsed < timeout_ms) {
    int status = 0;
    pid_t r = ::waitpid(_pid, &status, WNOHANG);
    if (r == _pid) {
      _reaped = true;
      _exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
      return;
    }
    if (r < 0) {
      return;
    }
    ::usleep(10000);
    elapsed += 10;
  }
  ::kill(_pid, SIGKILL);
  int status = 0;
  ::waitpid(_pid, &status, 0);
  _reaped = true;
  _exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

int BasaltPipe::wait() {
  if (_pid < 0) {
    return -1;
  }
  if (_reaped) {
    return _exit_code;
  }
  int status = 0;
  ::waitpid(_pid, &status, 0);
  _reaped = true;
  _exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  return _exit_code;
}

bool BasaltPipe::try_reap() {
  if (_pid < 0 || _reaped) {
    return _reaped;
  }
  int status = 0;
  if (::waitpid(_pid, &status, WNOHANG) != _pid) {
    return false;
  }
  _reaped = true;
  _exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  return true;
}

// ---------------------------------------------------------------------------
// BasaltPipe - line I/O
// ---------------------------------------------------------------------------
bool BasaltPipe::write_line(const std::string &line) {
  if (_stdin_fd < 0) {
    set_error("write_line: no child process");
    return false;
  }
  std::string data = line;
  data.push_back('\n');
  size_t total = 0;
  while (total < data.size()) {
    ssize_t n = ::write(_stdin_fd, data.data() + total, data.size() - total);
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      set_error(std::string("write() failed: ") + strerror(errno));
      return false;
    }
    total += static_cast<size_t>(n);
  }
  return true;
}

bool BasaltPipe::read_line(std::string &out) {
  return read_line(out, -1);
}

bool BasaltPipe::read_line(std::string &out, int timeout_ms) {
  if (_stdout_fd < 0) {
    set_error("read_line: no child process");
    return false;
  }
  if (take_line(out)) {
    return true;
  }
  int elapsed = 0;
  while (timeout_ms < 0 || elapsed < timeout_ms) {
    struct pollfd pfd;
    pfd.fd = _stdout_fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    int r = ::poll(&pfd, 1, kPollSliceMs);
    if (r < 0) {
      if (errno == EINTR) {
        continue;
      }
      set_error(std::string("poll() failed: ") + strerror(errno));
      return false;
    }
    if (pfd.revents & (POLLIN | POLLHUP | POLLERR)) {
      if (!read_chunk(_stdout_fd, _readahead)) {
        return false;
      }
      if (take_line(out)) {
        return true;
      }
      if (_readahead.empty()) {
        return false; // EOF with no complete line
      }
    }
    elapsed += kPollSliceMs;
  }
  return false;
}

bool BasaltPipe::read_line_with_progress(
    std::string &out, int total_timeout_ms,
    const std::function<void(const std::string &)> &on_progress) {
  if (_stdout_fd < 0) {
    set_error("read_line_with_progress: no child process");
    return false;
  }
  if (take_line(out)) {
    return true;
  }
  int elapsed = 0;
  while (total_timeout_ms < 0 || elapsed < total_timeout_ms) {
    struct pollfd pfds[2];
    pfds[0].fd = _stdout_fd;
    pfds[0].events = POLLIN;
    pfds[0].revents = 0;
    pfds[1].fd = _stderr_fd;
    pfds[1].events = POLLIN;
    pfds[1].revents = 0;
    int r = ::poll(pfds, 2, kPollSliceMs);
    if (r < 0) {
      if (errno == EINTR) {
        continue;
      }
      set_error(std::string("poll() failed: ") + strerror(errno));
      return false;
    }
    if (pfds[1].revents & (POLLIN | POLLHUP | POLLERR)) {
      std::string drained;
      while (drain_stderr(drained)) {
        // keep draining until the pipe is quiet
      }
      if (!drained.empty() && on_progress) {
        on_progress(drained);
      }
    }
    if (pfds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
      if (!read_chunk(_stdout_fd, _readahead)) {
        return false;
      }
      if (take_line(out)) {
        return true;
      }
      if (_readahead.empty()) {
        return false;
      }
    }
    elapsed += kPollSliceMs;
  }
  return false;
}

bool BasaltPipe::drain_stderr(std::string &out) {
  if (_stderr_fd < 0) {
    return false;
  }
  struct pollfd pfd;
  pfd.fd = _stderr_fd;
  pfd.events = POLLIN;
  pfd.revents = 0;
  if (::poll(&pfd, 1, 0) <= 0) {
    return false;
  }
  char buf[kReadChunk];
  ssize_t n = ::read(_stderr_fd, buf, sizeof(buf));
  if (n <= 0) {
    return false;
  }
  out.append(buf, static_cast<size_t>(n));
  return true;
}

// ---------------------------------------------------------------------------
// BasaltPipe - internals
// ---------------------------------------------------------------------------
bool BasaltPipe::read_chunk(int fd, std::string &into) {
  char buf[kReadChunk];
  ssize_t n = ::read(fd, buf, sizeof(buf));
  if (n < 0) {
    if (errno == EINTR) {
      return true;
    }
    set_error(std::string("read() failed: ") + strerror(errno));
    return false;
  }
  if (n == 0) {
    return false; // EOF
  }
  into.append(buf, static_cast<size_t>(n));
  return true;
}

bool BasaltPipe::take_line(std::string &out) {
  size_t pos = _readahead.find('\n');
  if (pos == std::string::npos) {
    return false;
  }
  out.assign(_readahead, 0, pos);
  _readahead.erase(0, pos + 1);
  if (!out.empty() && out.back() == '\r') {
    out.pop_back();
  }
  return true;
}

void BasaltPipe::close_all() {
  close_fds(&_stdin_fd, 1);
  close_fds(&_stdout_fd, 1);
  close_fds(&_stderr_fd, 1);
}

void BasaltPipe::set_error(const std::string &msg) {
  _error = msg;
  log_write(LEVEL_ERROR, "basalt", "%s", msg.c_str());
}