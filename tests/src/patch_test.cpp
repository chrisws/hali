// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// Regression tests for the patch parser. Structural markers must only be
// recognised at column 0, and the boundary must be exactly seven '=' signs,
// so banner rules printed by code (model_tune.cpp and friends) are not read
// as separators and silently truncate the OLD and NEW blocks.
#include <cassert>
#include <iostream>
#include <string>
#include <utility>
#include "patch.h"
using namespace std;
//
// A banner rule of the kind model_tune.cpp prints. The trailing escapes are
// literal backslash-n in the source text, exactly as they appear in a .cpp.
//
static const char * kBANNER_LINE =
    "  std::printf(\"======================\\n\\n\");";
//
// Markers are only structural at column 0.
//
static void test_marker_at_line_start() {
  const string text = "abc\ndef";
  assert(markerAtLineStart(text, 0));
  assert(!markerAtLineStart(text, 1));
  assert(!markerAtLineStart(text, 2));
  assert(markerAtLineStart(text, 4));
  cout << "test_marker_at_line_start passed" << endl;
}
//
// The boundary is exactly seven '=' signs on their own line.
//
static void test_boundary_line() {
  assert(isBoundaryLine("=======", 0));
  assert(isBoundaryLine("=======   ", 0));
  // Longer runs are banners, not separators.
  assert(!isBoundaryLine("======================", 0));
  assert(!isBoundaryLine("========", 0));
  // Trailing text makes it something else.
  assert(!isBoundaryLine("======= x", 0));
  cout << "test_boundary_line passed" << endl;
}
//
// Conflict detection must ignore banner rules inside ordinary source.
//
static void test_has_conflict_marker() {
  assert(hasConflictMarker("code\n=======\nmore"));
  assert(hasConflictMarker("<<<<<<< OLD\ncode\n>>>>>>> NEW"));
  assert(!hasConflictMarker(kBANNER_LINE));
  assert(!hasConflictMarker("  std::printf(\"========\");"));
  cout << "test_has_conflict_marker passed" << endl;
}
//
// The plain case still parses.
//
static void test_parse_simple() {
  const string patch = "<<<<<<< OLD\nalpha\nbeta\n=======\ngamma\n>>>>>>> NEW\n";
  auto [old_block, new_block] = parsePatch(patch);
  assert(old_block == "alpha\nbeta");
  assert(new_block == "gamma");
  cout << "test_parse_simple passed" << endl;
}
//
// The bug: a banner line inside the NEW block used to end the block.
//
static void test_parse_banner_not_separator() {
  const string patch = string("<<<<<<< OLD\n  int x = 1;\n=======\n")
                        + kBANNER_LINE + "\n  int y = 2;\n>>>>>>> NEW\n";
  auto [old_block, new_block] = parsePatch(patch);
  assert(old_block == "  int x = 1;");
  assert(new_block == string(kBANNER_LINE) + "\n  int y = 2;");
  cout << "test_parse_banner_not_separator passed" << endl;
}
//
// A whole-line run of more than seven '=' is a banner, not a boundary.
//
static void test_parse_long_equals_not_separator() {
  const string patch = string("<<<<<<< OLD\na\n=======\n")
                        + "======================\nb\n>>>>>>> NEW\n";
  auto [old_block, new_block] = parsePatch(patch);
  assert(old_block == "a");
  assert(new_block == "======================\nb");
  cout << "test_parse_long_equals_not_separator passed" << endl;
}
//
// A marker appearing mid-line is ordinary content.
//
static void test_parse_mid_line_marker_ignored() {
  const string patch = string("<<<<<<< OLD\na\n=======\n")
                        + "x ======= y\nb\n>>>>>>> NEW\n";
  auto [old_block, new_block] = parsePatch(patch);
  assert(old_block == "a");
  assert(new_block == "x ======= y\nb");
  cout << "test_parse_mid_line_marker_ignored passed" << endl;
}
void patch_test() {
  test_marker_at_line_start();
  test_boundary_line();
  test_has_conflict_marker();
  test_parse_simple();
  test_parse_banner_not_separator();
  test_parse_long_equals_not_separator();
  test_parse_mid_line_marker_ignored();
}