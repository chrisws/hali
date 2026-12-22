// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// basalt_pipe_test.cpp - child-process pipe wrapper tests
#include <cassert>
#include <string>
#include <unistd.h>
#include <vector>

#include "basalt_pipe.h"

namespace {

void test_spawn_and_read() {
  BasaltPipe pipe;
  assert(pipe.spawn_cmd("/bin/echo hello"));
  assert(pipe.alive() || !pipe.alive()); // echo may already have exited
  std::string line;
  assert(pipe.read_line(line, 2000));
  assert(line == "hello");
  assert(pipe.wait() == 0);
  assert(pipe.has_exited());
  assert(!pipe.alive());
}

void test_spawn_argv() {
  BasaltPipe pipe;
  std::vector<std::string> argv = {"/bin/echo", "two", "words"};
  assert(pipe.spawn(argv));
  std::string line;
  assert(pipe.read_line(line, 2000));
  assert(line == "two words");
  pipe.wait();
}

void test_quoted_paths_survive_split() {
  // A path containing spaces must reach the child intact.
  BasaltPipe pipe;
  assert(pipe.spawn_cmd("/bin/echo \"/tmp/with space.txt\""));
  std::string line;
  assert(pipe.read_line(line, 2000));
  assert(line == "/tmp/with space.txt");
  pipe.wait();
}

void test_round_trip_cat() {
  BasaltPipe pipe;
  assert(pipe.spawn({"/bin/cat"}));
  assert(pipe.write_line("ping"));
  std::string line;
  assert(pipe.read_line(line, 2000));
  assert(line == "ping");
  assert(pipe.write_line("INFO ready"));
  assert(pipe.read_line(line, 2000));
  assert(line == "INFO ready");
  pipe.kill(1000);
  assert(pipe.has_exited());
}

void test_read_timeout() {
  BasaltPipe pipe;
  assert(pipe.spawn({"/bin/sleep", "5"}));
  std::string line = "untouched";
  assert(!pipe.read_line(line, 100));
  assert(line == "untouched");
  pipe.kill(1000);
}

void test_exec_failure_exits_127() {
  BasaltPipe pipe;
  assert(pipe.spawn({"/nonexistent/basalt-binary"}));
  std::string line;
  assert(!pipe.read_line(line, 2000));
  assert(pipe.wait() == 127);
}

void test_rejects_empty_and_double_spawn() {
  BasaltPipe pipe;
  std::string err;
  assert(!pipe.spawn({}));
  assert(!pipe.error().empty());
  assert(pipe.spawn_cmd("/bin/sleep 5"));
  assert(!pipe.spawn_cmd("/bin/sleep 5"));
  pipe.kill(1000);
  (void)err;
}

void test_stderr_progress() {
  BasaltPipe pipe;
  assert(pipe.spawn({"/bin/sh", "-c", "echo oops 1>&2; echo done"}));
  std::string drained;
  std::string line;
  bool got_progress = false;
  assert(pipe.read_line_with_progress(line, 3000,
                                      [&drained, &got_progress](const std::string &s) {
                                        drained += s;
                                        got_progress = true;
                                      }));
  assert(line == "done");
  assert(got_progress);
  assert(drained.find("oops") != std::string::npos);
  pipe.wait();
}

void test_drain_stderr() {
  BasaltPipe pipe;
  assert(pipe.spawn({"/bin/sh", "-c", "echo warn 1>&2; sleep 0.3; echo ok"}));
  std::string drained;
  // Give the child a moment to write, then drain without blocking.
  for (int i = 0; i < 50 && drained.empty(); i++) {
    if (pipe.drain_stderr(drained)) {
      break;
    }
    usleep(10000);
  }
  assert(drained.find("warn") != std::string::npos);
  std::string line;
  assert(pipe.read_line(line, 3000));
  assert(line == "ok");
  pipe.wait();
}

void test_kill_reaps() {
  BasaltPipe pipe;
  assert(pipe.spawn({"/bin/sleep", "30"}));
  assert(pipe.alive());
  pipe.kill(500);
  assert(pipe.has_exited());
  assert(!pipe.alive());
}

void test_crlf_stripped() {
  BasaltPipe pipe;
  assert(pipe.spawn({"/bin/sh", "-c", "printf 'hello\\r\\n'"}));
  std::string line;
  assert(pipe.read_line(line, 2000));
  assert(line == "hello");
  pipe.wait();
}

void test_partial_lines_buffered() {
  // Two lines written in one burst must both come back separately.
  BasaltPipe pipe;
  assert(pipe.spawn({"/bin/sh", "-c", "printf 'A\\nB\\n'"}));
  std::string a;
  std::string b;
  assert(pipe.read_line(a, 2000));
  assert(pipe.read_line(b, 2000));
  assert(a == "A");
  assert(b == "B");
  pipe.wait();
}

} // namespace

void run_basalt_pipe_tests() {
  test_spawn_and_read();
  test_spawn_argv();
  test_quoted_paths_survive_split();
  test_round_trip_cat();
  test_read_timeout();
  test_exec_failure_exits_127();
  test_rejects_empty_and_double_spawn();
  test_stderr_progress();
  test_drain_stderr();
  test_kill_reaps();
  test_crlf_stripped();
  test_partial_lines_buffered();
}