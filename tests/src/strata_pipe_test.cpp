// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#include <iostream>
#include <cassert>
#include <string>
#include <thread>
#include <chrono>
#include "strata/strata_pipe.h"
using namespace std;
#define RUN_TEST(name) do {                         \
    std::cout << "Running " << #name << "... ";     \
    try { name(); std::cout << "PASSED\n"; }        \
    catch (const std::exception& e) {               \
      std::cout << "FAILED: " << e.what() << "\n";  \
    }                                               \
  } while(0)
// ---------------------------------------------------------------------------
// Tests use /bin/cat as a mock child process (echoes stdin → stdout)
// ---------------------------------------------------------------------------
static void test_spawn() {
  StrataPipe pipe;
  bool ok = pipe.spawn("/bin/cat");
  assert(ok && "spawn /bin/cat should succeed");
  assert(pipe.alive() && "cat should be alive after spawn");
  assert(pipe.pid() > 0 && "pid should be positive");
  assert(!pipe.has_exited() && "should not have exited yet");
  pipe.kill();
}
static void test_echo_single_line() {
  StrataPipe pipe;
  assert(pipe.spawn("/bin/cat"));
  assert(pipe.write_line("hello world"));
  string line;
  bool ok = pipe.read_line(line, 5000);
  assert(ok && "should read a line");
  assert(line == "hello world" && "cat should echo the line");
  pipe.kill();
}
static void test_echo_multiple_lines() {
  StrataPipe pipe;
  assert(pipe.spawn("/bin/cat"));
  assert(pipe.write_line("first"));
  assert(pipe.write_line("second"));
  assert(pipe.write_line("third"));
  string line;
  assert(pipe.read_line(line, 5000));
  assert(line == "first");
  assert(pipe.read_line(line, 5000));
  assert(line == "second");
  assert(pipe.read_line(line, 5000));
  assert(line == "third");
  pipe.kill();
}
static void test_read_timeout() {
  StrataPipe pipe;
  assert(pipe.spawn("/bin/cat"));
  // No data written, so read should time out
  string line;
  bool ok = pipe.read_line(line, 200); // 200ms timeout
  assert(!ok && "read should time out with no data");
  assert(!pipe.error().empty() && "should have a timeout error");
  pipe.kill();
}
static void test_kill_and_state() {
  StrataPipe pipe;
  assert(pipe.spawn("/bin/cat"));
  assert(pipe.alive());
  pipe.kill(1000);
  assert(!pipe.alive() && "should not be alive after kill");
  assert(pipe.has_exited() && "should have exited");
  assert(pipe.exit_code() != -1 && "should have an exit code");
}
static void test_wait() {
  StrataPipe pipe;
  assert(pipe.spawn("/bin/true"));
  // /bin/true exits immediately
  int code = pipe.wait();
  assert(code == 0 && "/bin/true should exit 0");
  assert(pipe.has_exited());
  assert(!pipe.alive());
}
static void test_eof() {
  StrataPipe pipe;
  assert(pipe.spawn("/bin/cat"));
  // Write a line, then close stdin to trigger EOF on cat's stdout
  assert(pipe.write_line("last line"));
  string line;
  assert(pipe.read_line(line, 5000));
  assert(line == "last line");
  // Close stdin — cat will see EOF and exit
  pipe.kill();
  // After kill, read should fail
  bool ok = pipe.read_line(line, 1000);
  assert(!ok && "read after kill should fail");
}
static void test_move_semantics() {
  StrataPipe pipe;
  assert(pipe.spawn("/bin/cat"));
  assert(pipe.alive());
  StrataPipe moved(std::move(pipe));
  assert(moved.alive() && "moved pipe should be alive");
  assert(moved.pid() > 0);
  assert(pipe.write_line("after move"));
  string line;
  assert(moved.read_line(line, 5000));
  assert(line == "after move");
  moved.kill();
}
static void test_double_kill_safe() {
  StrataPipe pipe;
  assert(pipe.spawn("/bin/cat"));
  pipe.kill();
  pipe.kill(); // second kill should be a no-op
  assert(pipe.has_exited());
}
static void test_write_after_kill() {
  StrataPipe pipe;
  assert(pipe.spawn("/bin/cat"));
  pipe.kill();
  // Writing to a dead pipe should fail gracefully
  bool ok = pipe.write_line("should fail");
  (void)ok; // may succeed (buffered) or fail — either is acceptable
  // The key is it doesn't crash
}
// Two lines written atomically via printf — guarantees they arrive in a
// single read() call, exercising the read-ahead buffer.
static void test_readahead_two_lines() {
  StrataPipe pipe;
  assert(pipe.spawn("/bin/sh -c \"printf 'line1\\nline2\\n'\""));
  string line;
  bool ok1 = pipe.read_line(line, 5000);
  assert(ok1 && "should read first line");
  assert(line == "line1" && "first line should be line1, got: " + line);
  bool ok2 = pipe.read_line(line, 5000);
  assert(ok2 && "should read second line from read-ahead");
  assert(line == "line2" && "second line should be line2, got: " + line);
  pipe.kill();
}
// Three lines at once — read-ahead must handle multiple buffered lines.
static void test_readahead_three_lines() {
  StrataPipe pipe;
  assert(pipe.spawn("/bin/sh -c \"printf 'a\\nb\\nc\\n'\""));
  string line;
  assert(pipe.read_line(line, 5000));
  assert(line == "a");
  assert(pipe.read_line(line, 5000));
  assert(line == "b");
  assert(pipe.read_line(line, 5000));
  assert(line == "c");
  pipe.kill();
}
void run_strata_pipe_tests() {
  std::cout << "\n=== StrataPipe Tests ===\n";
  RUN_TEST(test_spawn);
  RUN_TEST(test_echo_single_line);
  RUN_TEST(test_echo_multiple_lines);
  RUN_TEST(test_read_timeout);
  RUN_TEST(test_kill_and_state);
  RUN_TEST(test_wait);
  RUN_TEST(test_eof);
  RUN_TEST(test_move_semantics);
  RUN_TEST(test_double_kill_safe);
  RUN_TEST(test_write_after_kill);
  RUN_TEST(test_readahead_two_lines);
  RUN_TEST(test_readahead_three_lines);
  std::cout << "=== StrataPipe Tests Complete ===\n\n";
}