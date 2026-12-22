// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// basalt_stop_matcher_test.cpp - incremental stop-sequence matcher tests
#include <cassert>
#include <string>

#include "basalt_stop_matcher.h"

using hali::BasaltStopMatcher;

namespace {

void test_no_stops_emits_everything() {
  BasaltStopMatcher m;
  std::string emit;
  assert(!m.feed("hello", emit));
  assert(emit == "hello");
  assert(!m.feed(" world", emit));
  assert(emit == " world");
  assert(m.flush().empty());
}

void test_stop_within_single_chunk() {
  BasaltStopMatcher m;
  m.add_stop("</s>");
  std::string emit;
  assert(m.feed("hello</s> goodbye", emit));
  assert(emit == "hello");
  assert(m.stopped());
  assert(m.stop_position() == 5);
  // Subsequent feeds are inert.
  assert(m.feed("more", emit));
  assert(emit.empty());
}

void test_stop_split_across_chunks() {
  BasaltStopMatcher m;
  m.add_stop("END");
  std::string emit;
  assert(!m.feed("abcEN", emit));
  assert(emit == "abc"); // "EN" held back as possible stop tail
  assert(m.feed("Drest", emit));
  assert(emit.empty()); // "END" matched, nothing safe before it
  assert(m.stopped());
  assert(m.stop_position() == 3);
}

void test_tail_held_back_until_resolved() {
  BasaltStopMatcher m;
  m.add_stop("XY");
  std::string emit;
  assert(!m.feed("aX", emit));
  assert(emit == "a"); // "X" held back
  assert(m.feed("Y", emit)); // "XY" completes the stop
  assert(emit.empty());
  assert(m.stopped());
  assert(m.stop_position() == 1);
}

void test_flush_returns_buffered_tail() {
  BasaltStopMatcher m;
  m.add_stop("ZZZ");
  std::string emit;
  assert(!m.feed("ab", emit));
  assert(emit == "ab");
  assert(!m.feed("cd", emit));
  assert(emit == "cd");
  assert(m.flush().empty());
  // Tail held back at end of stream is returned by flush.
  BasaltStopMatcher m2;
  m2.add_stop("ZZZ");
  assert(!m2.feed("tail", emit));
  assert(emit == "ta"); // "il" held back (max_stop_len-1 = 2)
  assert(m2.flush() == "il");
}

void test_multiple_stops() {
  BasaltStopMatcher m;
  m.add_stop("[END]");
  m.add_stop("<|stop|>");
  std::string emit;
  assert(!m.feed("data<|stop", emit));
  assert(emit == "dat"); // 7-byte tail held back for the 8-byte stop
  assert(m.feed("|>rest", emit));
  assert(m.stopped());
  assert(emit == "a");
  assert(m.stop_position() == 4);
}

void test_reset_clears_state() {
  BasaltStopMatcher m;
  m.add_stop("END");
  std::string emit;
  assert(m.feed("abcEND", emit));
  assert(m.stopped());
  m.reset();
  assert(!m.stopped());
  assert(!m.feed("xyz", emit));
  assert(emit == "x"); // "yz" held back for the 3-byte stop
  assert(m.stop_position() == 0);
}

void test_clear_stops_disables_matching() {
  BasaltStopMatcher m;
  m.add_stop("END");
  m.clear_stops();
  assert(!m.has_stops());
  std::string emit;
  assert(!m.feed("abcEND", emit));
  assert(emit == "abcEND");
}

void test_empty_stop_ignored() {
  BasaltStopMatcher m;
  m.add_stop("");
  assert(!m.has_stops());
  assert(m.max_stop_len() == 0);
}

void test_stop_at_chunk_boundary() {
  BasaltStopMatcher m;
  m.add_stop("STOP");
  std::string emit;
  assert(!m.feed("before", emit));
  assert(emit == "bef"); // "ore" held back (max_stop_len-1 = 3)
  assert(m.feed("STOPafter", emit));
  assert(m.stopped());
  assert(emit == "ore");
  assert(m.stop_position() == 6);
}

} // namespace

void run_basalt_stop_matcher_tests() {
  test_no_stops_emits_everything();
  test_stop_within_single_chunk();
  test_stop_split_across_chunks();
  test_tail_held_back_until_resolved();
  test_flush_returns_buffered_tail();
  test_multiple_stops();
  test_reset_clears_state();
  test_clear_stops_disables_matching();
  test_empty_stop_ignored();
  test_stop_at_chunk_boundary();
}