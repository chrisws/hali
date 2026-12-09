// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// strata_pipe.h - child-process pipe wrapper for Strata engine
//
// Wraps a spawned child process with line-based stdin/stdout I/O.
// Used by StrataEngine to communicate with the Strata inference
// binary (strata-hy4, strata-inkling, strata-ling32) over a
// simple line protocol.
#ifndef STRATA_PIPE_H
#define STRATA_PIPE_H
#include <string>
#include <vector>
#include <functional>
#include <unistd.h>
#include <sys/wait.h>
#include <cerrno>
#include <cstring>
#include <cstdio>
#include <utility>
// ---------------------------------------------------------------------------
// StrataPipe - owns a child process and its stdin/stdout pipes
// ---------------------------------------------------------------------------
struct StrataPipe {
  StrataPipe() = default;
  ~StrataPipe() { close_all(); }
  // non-copyable
  StrataPipe(const StrataPipe &) = delete;
  StrataPipe &operator=(const StrataPipe &) = delete;
  // movable
  StrataPipe(StrataPipe &&other) noexcept
    : _pid(std::exchange(other._pid, -1))
    , _stdin_fd(std::exchange(other._stdin_fd, -1))
    , _stdout_fd(std::exchange(other._stdout_fd, -1))
    , _stderr_fd(std::exchange(other._stderr_fd, -1))
    , _exit_code(std::exchange(other._exit_code, -1))
    , _reaped(std::exchange(other._reaped, true))
    , _error(std::move(other._error))
    , _readahead(std::move(other._readahead)) {}
  // --- lifecycle -----------------------------------------------------------
  // Spawn a child process. `cmd` is the full command line
  // (e.g. "/path/to/strata-hy4 --model /path/to/model.basalt").
  // Returns true on success.
  bool spawn(const std::string &cmd);
  // Check whether the child is still running (non-blocking).
  bool alive() const;
  // Send SIGTERM, then SIGKILL after `timeout_ms` if still alive.
  void kill(int timeout_ms = 3000);
  // Block until the child exits. Returns exit code.
  int wait();
  // Non-blocking reap. Returns true if we reaped it.
  bool try_reap();
  int exit_code() const { return _exit_code; }
  bool has_exited() const { return _reaped; }
  // --- line I/O ------------------------------------------------------------
  // Write a single line (newline-terminated) to the child's stdin.
  // Returns true on success.
  bool write_line(const std::string &line);
  // Read a single line (newline-terminated) from the child's stdout.
  // Returns true if a line was read; false on EOF or error.
  // `out` receives the line without the trailing newline.
  bool read_line(std::string &out);
  // Read a line with a timeout (milliseconds). Returns true on success.
  bool read_line(std::string &out, int timeout_ms);
  // Read a line with a total timeout, calling `on_progress` with any
  // stderr data drained during the wait. Returns true on success.
  bool read_line_with_progress(std::string &out, int total_timeout_ms,
                               const std::function<void(const std::string &)> &on_progress);
  // Non-blocking drain of all available stderr data.
  // Returns true if any data was read.
  bool drain_stderr(std::string &out);
  // --- diagnostics ---------------------------------------------------------
  const std::string &error() const { return _error; }
  pid_t pid() const { return _pid; }
private:
  void close_all();
  void set_error(const std::string &msg);
  pid_t         _pid        = -1;
  int           _stdin_fd   = -1;  // write end of stdin pipe
  int           _stdout_fd  = -1;  // read end of stdout pipe
  int           _stderr_fd  = -1;  // read end of stderr pipe
  int           _exit_code  = -1;
  bool          _reaped     = false;
  std::string   _error;
  std::string   _readahead;  // bytes read from stdout but not yet consumed as a line
};
#endif // STRATA_PIPE_H