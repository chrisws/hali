// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// basalt_pipe.h - child-process pipe wrapper for the Basalt engine
//
// Wraps a spawned Basalt child process with line-based stdin/stdout I/O.
// BasaltEngine drives the `basalt serve` binary over this pipe using its
// line protocol (INFO / READY / GEN / DONE / ERR / STOP).
//
// The wrapper is protocol-agnostic: it knows nothing about Basalt messages,
// only about spawning, line framing, timeouts and reaping.
#ifndef BASALT_PIPE_H
#define BASALT_PIPE_H

#include <functional>
#include <string>
#include <vector>
#include <unistd.h>
#include <sys/wait.h>

// ---------------------------------------------------------------------------
// BasaltPipe - owns a child process and its stdin/stdout/stderr pipes
// ---------------------------------------------------------------------------
struct BasaltPipe {
  BasaltPipe() = default;
  ~BasaltPipe() { close_all(); }

  // non-copyable
  BasaltPipe(const BasaltPipe &) = delete;
  BasaltPipe &operator=(const BasaltPipe &) = delete;

  // movable
  BasaltPipe(BasaltPipe &&other) noexcept;
  BasaltPipe &operator=(BasaltPipe &&other) noexcept;

  // --- lifecycle -----------------------------------------------------------
  // Spawn the child with an explicit argv vector (argv[0] is the program).
  // Returns true on success; `error()` describes the failure otherwise.
  bool spawn(const std::vector<std::string> &argv);
  // Spawn from a single command string. Arguments are split on whitespace,
  // honouring single and double quotes (paths with spaces survive).
  bool spawn_cmd(const std::string &cmd);
  // Check whether the child is still running (non-blocking).
  bool alive() const;
  // Send SIGTERM, then SIGKILL after `timeout_ms` if still alive.
  void kill(int timeout_ms = 3000);
  // Block until the child exits. Returns the exit code (-1 if signalled).
  int wait();
  // Non-blocking reap. Returns true if we reaped it.
  bool try_reap();
  int exit_code() const { return _exit_code; }
  bool has_exited() const { return _reaped; }

  // --- line I/O ------------------------------------------------------------
  // Write a single newline-terminated line to the child's stdin.
  bool write_line(const std::string &line);
  // Blocking read of one line, without the trailing newline. False on EOF.
  bool read_line(std::string &out);
  // Read one line, giving up after `timeout_ms`. False on timeout or EOF.
  bool read_line(std::string &out, int timeout_ms);
  // Read one line with a total timeout, invoking `on_progress` with any
  // stderr data drained while waiting. False on timeout or EOF.
  bool read_line_with_progress(std::string &out, int total_timeout_ms,
                               const std::function<void(const std::string &)> &on_progress);
  // Non-blocking drain of all available stderr data. True if any was read.
  bool drain_stderr(std::string &out);

  // --- diagnostics ---------------------------------------------------------
  const std::string &error() const { return _error; }
  pid_t pid() const { return _pid; }

private:
  bool spawn_impl(const std::vector<std::string> &argv);
  bool read_chunk(int fd, std::string &into);
  bool take_line(std::string &out);
  void close_all();
  void set_error(const std::string &msg);

  pid_t        _pid       = -1;
  int          _stdin_fd  = -1;   // write end of the stdin pipe
  int          _stdout_fd = -1;   // read end of the stdout pipe
  int          _stderr_fd = -1;   // read end of the stderr pipe
  int          _exit_code = -1;
  bool         _reaped    = false;
  std::string  _error;
  std::string  _readahead;        // stdout bytes not yet consumed as a line
};

#endif // BASALT_PIPE_H