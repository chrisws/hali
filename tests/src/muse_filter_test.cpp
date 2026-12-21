// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// Unit tests for Muse output filter recipient parsing

#include <cassert>
#include <cstdio>
#include "llama/llama_sb.h"

static int tests_run = 0;
static int tests_passed = 0;

#define TEST(name) \
  do { \
    tests_run++; \
    printf("  %-50s ", #name); \
    if (test_##name()) { tests_passed++; printf("PASS\n"); } \
    else { printf("FAIL\n"); } \
  } while (0)

// --- test cases -----------------------------------------------------------

static bool test_parse_recipient_self() {
  string result = Llama::parse_muse_recipient_static("assistant to=self");
  assert(result == "self");
  return true;
}

static bool test_parse_recipient_commentary() {
  string result = Llama::parse_muse_recipient_static("assistant to=commentary");
  assert(result == "commentary");
  return true;
}

static bool test_parse_recipient_user() {
  string result = Llama::parse_muse_recipient_static("assistant to=user");
  assert(result == "user");
  return true;
}

static bool test_parse_recipient_default_user() {
  // No "to=" part should default to "user"
  string result = Llama::parse_muse_recipient_static("assistant");
  assert(result == "user");
  return true;
}

static bool test_parse_recipient_empty() {
  // Empty header should default to "user"
  string result = Llama::parse_muse_recipient_static("");
  assert(result == "user");
  return true;
}

static bool test_parse_recipient_with_trailing_space() {
  string result = Llama::parse_muse_recipient_static("assistant to=self ");
  assert(result == "self");
  return true;
}

static bool test_parse_recipient_with_newline() {
  string result = Llama::parse_muse_recipient_static("assistant to=commentary\n");
  assert(result == "commentary");
  return true;
}

static bool test_parse_recipient_with_special_token() {
  // Header might contain <| before the recipient ends
  string result = Llama::parse_muse_recipient_static("assistant to=user<|");
  assert(result == "user");
  return true;
}

static bool test_parse_recipient_to_at_end() {
  // "to=" at the very end with no value
  string result = Llama::parse_muse_recipient_static("assistant to=");
  assert(result == "");  // empty recipient
  return true;
}

static bool test_parse_recipient_with_tab() {
  string result = Llama::parse_muse_recipient_static("assistant to=self\t");
  assert(result == "self");
  return true;
}

// --- entry point -------------------------------------------------------------


static bool test_find_marker_start() {
  size_t pos = Llama::muse_find_marker_static("hello <|start|>world");
  assert(pos == 6);
  return true;
}

static bool test_find_marker_message() {
  size_t pos = Llama::muse_find_marker_static("assistant to=self<|message|>content");
  assert(pos == 17);
  return true;
}

static bool test_find_marker_eom() {
  size_t pos = Llama::muse_find_marker_static("some text<|eom|>");
  assert(pos == 9);
  return true;
}

static bool test_find_marker_end() {
  size_t pos = Llama::muse_find_marker_static("done<|end|>");
  assert(pos == 4);
  return true;
}

static bool test_find_marker_none() {
  size_t pos = Llama::muse_find_marker_static("no markers here");
  assert(pos == string::npos);
  return true;
}

static bool test_find_marker_empty() {
  size_t pos = Llama::muse_find_marker_static("");
  assert(pos == string::npos);
  return true;
}

static bool test_find_marker_at_start() {
  size_t pos = Llama::muse_find_marker_static("<|start|>assistant to=self");
  assert(pos == 0);
  return true;
}

static bool test_find_marker_split_prefix() {
  // Partial marker should NOT be found
  size_t pos = Llama::muse_find_marker_static("<|sta");
  assert(pos == string::npos);
  return true;
}

// --- muse_could_be_prefix_static tests ---------------------------------------

static bool test_prefix_empty() {
  assert(!Llama::muse_could_be_prefix_static(""));
  return true;
}

static bool test_prefix_single_lt() {
  assert(Llama::muse_could_be_prefix_static("<"));
  return true;
}

static bool test_prefix_lt_pipe() {
  assert(Llama::muse_could_be_prefix_static("<|"));
  return true;
}

static bool test_prefix_start_partial() {
  assert(Llama::muse_could_be_prefix_static("<|start"));
  return true;
}

static bool test_prefix_full_marker() {
  // A complete marker IS a prefix of itself (size <= mlen)
  assert(Llama::muse_could_be_prefix_static("<|eom|>"));
  return true;
}

static bool test_prefix_not_a_marker() {
  assert(!Llama::muse_could_be_prefix_static("hello"));
  return true;
}

static bool test_prefix_too_long() {
  // Longer than any marker
  assert(!Llama::muse_could_be_prefix_static("<|start|>extra"));
  return true;
}

static bool test_prefix_lt_only() {
  // "<" is a prefix of all markers
  assert(Llama::muse_could_be_prefix_static("<"));
  return true;
}

static bool test_prefix_pipe_only() {
  // "|" alone is NOT a prefix of any marker (they all start with "<")
  assert(!Llama::muse_could_be_prefix_static("|"));
  return true;
}

// --- entry point -------------------------------------------------------------

void muse_filter_test() {
  printf("\nMuse output filter tests\n");
  printf("========================\n");

  TEST(parse_recipient_self);
  TEST(parse_recipient_commentary);
  TEST(parse_recipient_user);
  TEST(parse_recipient_default_user);
  TEST(parse_recipient_empty);
  TEST(parse_recipient_with_trailing_space);
  TEST(parse_recipient_with_newline);
  TEST(parse_recipient_with_special_token);
  TEST(parse_recipient_to_at_end);
  TEST(parse_recipient_with_tab);

  printf("\n-- muse_find_marker_static --\n");
  TEST(find_marker_start);
  TEST(find_marker_message);
  TEST(find_marker_eom);
  TEST(find_marker_end);
  TEST(find_marker_none);
  TEST(find_marker_empty);
  TEST(find_marker_at_start);
  TEST(find_marker_split_prefix);

  printf("\n-- muse_could_be_prefix_static --\n");
  TEST(prefix_empty);
  TEST(prefix_single_lt);
  TEST(prefix_lt_pipe);
  TEST(prefix_start_partial);
  TEST(prefix_full_marker);
  TEST(prefix_not_a_marker);
  TEST(prefix_too_long);
  TEST(prefix_lt_only);
  TEST(prefix_pipe_only);

  printf("\n%d/%d tests passed\n", tests_passed, tests_run);
}
