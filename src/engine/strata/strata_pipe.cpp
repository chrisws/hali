// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#include "strata_pipe.h"
#include "util/logging.h"
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <vector>
#include <sys/resource.h>
// ---------------------------------------------------------------------------
// StrataPipe
// ---------------------------------------------------------------------------
bool StrataPipe::spawn(const std::string &cmd) {
  int stdin_pipe[2];
  int stdout_pipe[2];
  int stderr_pipe[2];
  if (pipe(stdin_pipe) != 0) {
    set_error("pipe(stdin) failed: " + std::string(strerror(errno)));
    return false;
  }
  if (pipe(stdout_pipe) != 0) {
    close(stdin_pipe[0]);
    close(stdin_pipe[1]);
    set_error("pipe(stdout) failed: " + std::string(strerror(errno)));
    return false;
  }
  if (pipe(stderr_pipe) != 0) {
    close(stdin_pipe[0]);
    close(stdin_pipe[1]);
    close(stdout_pipe[0]);
    close(stdout_pipe[1]);
    set_error("pipe(stderr) failed: " + std::string(strerror(errno)));
    return false;
  }
  // Raise RLIMIT_MEMLOCK so the child can mlock the PLE table (20+ GiB)
  // without falling back to disk page faults.
  {
    struct rlimit rl;
    if (getrlimit(RLIMIT_MEMLOCK, &rl) == 0) {
      rl.rlim_cur = RLIM_INFINITY;
      rl.rlim_max = RLIM_INFINITY;
      if (setrlimit(RLIMIT_MEMLOCK, &rl) != 0) {
        log_write(LEVEL_DEBUG, "strata",
                  "setrlimit(RLIMIT_MEMLOCK) failed: %s (continuing)",
                  strerror(errno));
      } else {
        log_write(LEVEL_INFO, "strata",
                  "RLIMIT_MEMLOCK set to unlimited");
      }
    }
  }
  pid_t pid = fork();
  if (pid < 0) {
    close(stdin_pipe[0]);
    close(stdin_pipe[1]);
    close(stdout_pipe[0]);
    close(stdout_pipe[1]);
    close(stderr_pipe[0]);
    close(stderr_pipe[1]);
    set_error("fork() failed: " + std::string(strerror(errno)));
    return false;
  }
  if (pid == 0) {
    // --- child ---
    close(stdin_pipe[1]);
    close(stdout_pipe[0]);
    close(stderr_pipe[0]);
    dup2(stdin_pipe[0], STDIN_FILENO);
    dup2(stdout_pipe[1], STDOUT_FILENO);
    dup2(stderr_pipe[1], STDERR_FILENO);
    close(stdin_pipe[0]);
    close(stdout_pipe[1]);
    close(stderr_pipe[1]);
    // split command into argv
    std::vector<std::string> args;
    std::string token;
    for (char c : cmd) {
      if (c == ' ') {
        if (!token.empty()) { args.push_back(token); token.clear(); }
      } else {
        token += c;
      }
    }
    if (!token.empty()) { args.push_back(token); }
    std::vector<char *> argv;
    argv.reserve(args.size() + 1);
    for (auto &a : args) { argv.push_back(&a[0]); }
    argv.push_back(nullptr);
    execvp(argv[0], argv.data());
    // if we get here, exec failed
    fprintf(stderr, "strata_pipe: execvp(%s) failed: %s\n",
            argv[0], strerror(errno));
    _exit(127);
  }
  // --- parent ---
  close(stdin_pipe[0]);
  close(stdout_pipe[1]);
  close(stderr_pipe[1]);
  _pid       = pid;
  _stdin_fd  = stdin_pipe[1];
  _stdout_fd = stdout_pipe[0];
  _stderr_fd = stderr_pipe[0];
  _reaped    = false;
  _exit_code = -1;
  _error.clear();
  return true;
}
bool StrataPipe::alive() const {
  if (_pid < 0) { return false; }
  if (_reaped) { return false; }
  return ::kill(_pid, 0) == 0;
}
void StrataPipe::kill(int timeout_ms) {
  if (_pid < 0 || _reaped) { return; }
  ::kill(_pid, SIGTERM);
  // wait up to timeout_ms for graceful exit
  int elapsed = 0;
  while (elapsed < timeout_ms) {
    int status;
    pid_t r = waitpid(_pid, &status, WNOHANG);
    if (r == _pid) {
      _reaped = true;
      _exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
      return;
    }
    if (r < 0) { return; }
    usleep(10000); // 10 ms
    elapsed += 10;
  }
  // still alive — force kill
  ::kill(_pid, SIGKILL);
  int status;
  waitpid(_pid, &status, 0);
  _reaped = true;
  _exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}
int StrataPipe::wait() {
  if (_pid < 0) { return -1; }
  if (_reaped) { return _exit_code; }
  int status = 0;
  pid_t r = waitpid(_pid, &status, 0);
  if (r < 0) {
    set_error("waitpid() failed: " + std::string(strerror(errno)));
    return -1;
  }
  _reaped = true;
  _exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  return _exit_code;
}
bool StrataPipe::try_reap() {
  if (_pid < 0 || _reaped) { return false; }
  int status = 0;
  pid_t r = waitpid(_pid, &status, WNOHANG);
  if (r == _pid) {
    _reaped = true;
    _exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return true;
  }
  return false;
}
bool StrataPipe::write_line(const std::string &line) {
  if (_stdin_fd < 0) {
    set_error("write_line: stdin fd not open");
    return false;
  }
  std::string data = line + "\n";
  size_t written = 0;
  while (written < data.size()) {
    ssize_t n = write(_stdin_fd, data.data() + written, data.size() - written);
    if (n < 0) {
      if (errno == EINTR) { continue; }
      set_error("write() failed: " + std::string(strerror(errno)));
      return false;
    }
    written += (size_t)n;
  }
  return true;
}
bool StrataPipe::read_line(std::string &out) {
  return read_line(out, -1); // no timeout
}
bool StrataPipe::read_line(std::string &out, int timeout_ms) {
  if (_stdout_fd < 0) {
    set_error("read_line: stdout fd not open");
    return false;
  }
  out.clear();
  // Check read-ahead buffer for a complete line already
  if (!_readahead.empty()) {
    size_t nl = _readahead.find('\n');
    if (nl != std::string::npos) {
      out = _readahead.substr(0, nl);
      _readahead.erase(0, nl + 1);
      return true;
    }
    // No complete line yet — carry over into out
    out += _readahead;
    _readahead.clear();
  }
  char buf[4096];
  while (true) {
    // poll for availability
    if (timeout_ms >= 0) {
      struct pollfd pfd;
      pfd.fd = _stdout_fd;
      pfd.events = POLLIN;
      int pr = poll(&pfd, 1, timeout_ms);
      if (pr < 0) {
        if (errno == EINTR) { continue; }
        set_error("poll() failed: " + std::string(strerror(errno)));
        return false;
      }
      if (pr == 0) {
        set_error("read_line: timeout");
        return false;
      }
    }
    ssize_t n = read(_stdout_fd, buf, sizeof(buf));
    if (n < 0) {
      if (errno == EINTR) { continue; }
      set_error("read() failed: " + std::string(strerror(errno)));
      return false;
    }
    if (n == 0) {
      // EOF
      if (!out.empty()) { return true; } // return partial line
      return false;
    }
    for (ssize_t i = 0; i < n; ++i) {
      if (buf[i] == '\n') {
        // Store any remaining bytes after the newline in read-ahead
        if (i + 1 < n) {
          _readahead.assign(buf + i + 1, (size_t)(n - i - 1));
        }
        return true; // complete line
      }
      out += buf[i];
    }
  }
}
bool StrataPipe::read_line_with_progress(std::string &out, int total_timeout_ms,
                                         const std::function<void(const std::string &)> &on_progress) {
  if (_stdout_fd < 0) {
    set_error("read_line_with_progress: stdout fd not open");
    return false;
  }
  out.clear();
  // Check read-ahead buffer for a complete line already
  if (!_readahead.empty()) {
    size_t nl = _readahead.find('\n');
    if (nl != std::string::npos) {
      out = _readahead.substr(0, nl);
      _readahead.erase(0, nl + 1);
      log_write(LEVEL_DEBUG, "strata_pipe",
                "complete line from read-ahead: [%s]", out.c_str());
      return true;
    }
    // No complete line yet — carry over into out
    out += _readahead;
    _readahead.clear();
  }
  char buf[4096];
  const int poll_interval_ms = 500;
  // Track real wall-clock time to avoid inflating the timeout
  // when poll() returns early due to available data.
  struct timespec t_start, t_now;
  clock_gettime(CLOCK_MONOTONIC, &t_start);
  int poll_count = 0;
  int data_reads = 0;
  while (true) {
    clock_gettime(CLOCK_MONOTONIC, &t_now);
    long elapsed_ms = (t_now.tv_sec - t_start.tv_sec) * 1000L +
                      (t_now.tv_nsec - t_start.tv_nsec) / 1000000L;
    if (elapsed_ms >= total_timeout_ms) {
      log_write(LEVEL_ERROR, "strata_pipe",
                "TIMEOUT after %ldms: polls=%d data_reads=%d partial=[%s]",
                elapsed_ms, poll_count, data_reads, out.c_str());
      set_error("read_line_with_progress: timeout");
      return false;
    }
    struct pollfd pfd;
    pfd.fd = _stdout_fd;
    pfd.events = POLLIN;
    int pr = poll(&pfd, 1, poll_interval_ms);
    poll_count++;
    if (pr < 0) {
      if (errno == EINTR) { continue; }
      set_error("poll() failed: " + std::string(strerror(errno)));
      return false;
    }
    if (pr == 0) {
      // No data within poll interval — drain stderr and report progress
      if (on_progress) {
        std::string chunk;
        while (drain_stderr(chunk)) {
          on_progress(chunk);
        }
      }
      // Log every 20th empty poll (every 10s) to show we're still alive
      if (poll_count % 20 == 0) {
        log_write(LEVEL_INFO, "strata_pipe",
                  "still waiting... elapsed=%ldms polls=%d partial_len=%zu",
                  elapsed_ms, poll_count, out.size());
      }
      continue;
    }
    // Data available on stdout
    ssize_t n = read(_stdout_fd, buf, sizeof(buf));
    if (n < 0) {
      if (errno == EINTR) { continue; }
      set_error("read() failed: " + std::string(strerror(errno)));
      return false;
    }
    if (n == 0) {
      log_write(LEVEL_ERROR, "strata_pipe",
                "EOF on stdout after %ldms: polls=%d data_reads=%d partial=[%s]",
                elapsed_ms, poll_count, data_reads, out.c_str());
      if (!out.empty()) { return true; }
      return false;
    }
    data_reads++;
    log_write(LEVEL_DEBUG, "strata_pipe",
              "read %zd bytes from stdout (read #%d, elapsed=%ldms): [%.*s]",
              (long)n, data_reads, elapsed_ms, (int)n, buf);
    for (ssize_t i = 0; i < n; ++i) {
      if (buf[i] == '\n') {
        // Store any remaining bytes after the newline in read-ahead
        if (i + 1 < n) {
          _readahead.assign(buf + i + 1, (size_t)(n - i - 1));
        }
        log_write(LEVEL_DEBUG, "strata_pipe",
                  "complete line after %ldms: [%s]", elapsed_ms, out.c_str());
        return true;
      }
      out += buf[i];
    }
  }
}
bool StrataPipe::drain_stderr(std::string &out) {
  if (_stderr_fd < 0) { return false; }
  out.clear();
  char buf[4096];
  // Non-blocking read: poll with 0 timeout
  struct pollfd pfd;
  pfd.fd = _stderr_fd;
  pfd.events = POLLIN;
  int pr = poll(&pfd, 1, 0);
  if (pr <= 0) { return false; }
  ssize_t n = read(_stderr_fd, buf, sizeof(buf));
  if (n <= 0) { return false; }
  out.assign(buf, (size_t)n);
  return true;
}
void StrataPipe::close_all() {
  if (_stdin_fd >= 0) { close(_stdin_fd); _stdin_fd = -1; }
  if (_stdout_fd >= 0) { close(_stdout_fd); _stdout_fd = -1; }
  if (_stderr_fd >= 0) { close(_stderr_fd); _stderr_fd = -1; }
  // don't kill here — destructor should call kill() first if needed
}
void StrataPipe::set_error(const std::string &msg) {
  _error = msg;
}