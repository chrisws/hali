// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include <cctype>
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "sysinfo.h"

using namespace std;
namespace fs = std::filesystem;

static const string TEST_DIR = "/tmp/hali_test_sysinfo";

static void setup() {
  fs::create_directories(TEST_DIR);
}

static void cleanup() {
  fs::remove_all(TEST_DIR);
}

//
// Write exact bytes to a file (NUL-safe, no trailing-newline munging)
//
static void write_file(const string &path, const string &content) {
  ofstream f(path, ios::binary);
  f.write(content.data(), static_cast<streamsize>(content.size()));
}

//
// Read the integer that follows a labelled field, e.g. "lines:      2".
// Fails loudly when the field is missing rather than silently passing.
//
static long field_long(const string &result, const string &label) {
  size_t pos = result.find(label);
  if (pos == string::npos) {
    cerr << "FAIL: field '" << label << "' missing from:\n" << result << endl;
  }
  assert(pos != string::npos);
  size_t i = pos + label.size();
  while (i < result.size() && (result[i] == ' ' || result[i] == '\t')) {
    i++;
  }
  size_t first_digit = i;
  long value = 0;
  while (i < result.size() && isdigit(static_cast<unsigned char>(result[i]))) {
    value = value * 10 + (result[i] - '0');
    i++;
  }
  assert(i > first_digit);
  return value;
}

//
// True when the labelled field is present in the output
//
static bool has_field(const string &result, const string &label) {
  return result.find(label) != string::npos;
}

static void test_stat_file() {
  setup();
  string path = TEST_DIR + "/test.txt";
  // "hello world\n" + "foo bar baz\n" = 24 bytes, 2 lines, 5 words
  write_file(path, "hello world\nfoo bar baz\n");

  string result = stat_file(path);
  assert(result.find("path:") != string::npos);
  assert(result.find("regular file") != string::npos);
  assert(result.find("permissions:") != string::npos);
  assert(field_long(result, "lines:") == 2);
  assert(field_long(result, "words:") == 5);
  assert(field_long(result, "chars:") == 24);

  cleanup();
  cout << "test_stat_file passed" << endl;
}

//
// A file that does not end in a newline still ends with a line of its own, and
// its final word is not counted twice.
//
static void test_stat_no_trailing_newline() {
  setup();
  string path = TEST_DIR + "/single.txt";
  // "hello world" = 11 bytes, 1 line, 2 words
  write_file(path, "hello world");

  string result = stat_file(path);
  assert(field_long(result, "lines:") == 1);
  assert(field_long(result, "words:") == 2);
  assert(field_long(result, "chars:") == 11);

  cleanup();
  cout << "test_stat_no_trailing_newline passed" << endl;
}

//
// A file that ends in whitespace keeps its word count at the value seen so far
//
static void test_stat_ends_with_whitespace() {
  setup();
  string path = TEST_DIR + "/spaces.txt";
  // "foo bar \n" = 8 bytes, 1 line, 2 words
  write_file(path, "foo bar \n");

  string result = stat_file(path);
  assert(field_long(result, "lines:") == 1);
  assert(field_long(result, "words:") == 2);
  assert(field_long(result, "chars:") == 9);

  cleanup();
  cout << "test_stat_ends_with_whitespace passed" << endl;
}

//
// Blank lines still count as lines but contribute no words
//
static void test_stat_blank_lines() {
  setup();
  string path = TEST_DIR + "/blank.txt";
  // "\n\n" = 2 bytes, 2 lines, 0 words
  write_file(path, "\n\n");

  string result = stat_file(path);
  assert(field_long(result, "lines:") == 2);
  assert(field_long(result, "words:") == 0);
  assert(field_long(result, "chars:") == 2);

  cleanup();
  cout << "test_stat_blank_lines passed" << endl;
}

//
// A single trailing newline does not add an empty line of its own
//
static void test_stat_single_newline() {
  setup();
  string path = TEST_DIR + "/one_nl.txt";
  write_file(path, "\n");

  string result = stat_file(path);
  assert(field_long(result, "lines:") == 1);
  assert(field_long(result, "words:") == 0);
  assert(field_long(result, "chars:") == 1);

  cleanup();
  cout << "test_stat_single_newline passed" << endl;
}

//
// CRLF line endings: the carriage return is treated as whitespace, so the
// line count is unchanged and no stray words appear
//
static void test_stat_crlf() {
  setup();
  string path = TEST_DIR + "/crlf.txt";
  // "a b\r\nc d\r\n" = 10 bytes, 2 lines, 4 words
  write_file(path, "a b\r\nc d\r\n");

  string result = stat_file(path);
  assert(field_long(result, "lines:") == 2);
  assert(field_long(result, "words:") == 4);
  assert(field_long(result, "chars:") == 10);

  cleanup();
  cout << "test_stat_crlf passed" << endl;
}

//
// Text counts are omitted for an empty file rather than reported as zeros
//
static void test_stat_empty_file() {
  setup();
  string path = TEST_DIR + "/empty.txt";
  write_file(path, "");

  string result = stat_file(path);
  assert(has_field(result, "lines:") == false);
  assert(has_field(result, "words:") == false);
  assert(has_field(result, "chars:") == false);
  assert(result.find("regular file") != string::npos);

  cleanup();
  cout << "test_stat_empty_file passed" << endl;
}

static void test_stat_missing() {
  string result = stat_file("/tmp/hali_nonexistent_xyz");
  assert(result.find("ERROR") != string::npos);
  cout << "test_stat_missing passed" << endl;
}

static void test_stat_directory() {
  setup();
  string result = stat_file(TEST_DIR);
  assert(result.find("directory") != string::npos);
  cleanup();
  cout << "test_stat_directory passed" << endl;
}

static void test_sysinfo() {
  string result = sysinfo_text();
  assert(result.find("os:") != string::npos);
  assert(result.find("uid:gid:") != string::npos);
  assert(result.find("user:") != string::npos);
  assert(result.find("cwd:") != string::npos);
  cout << "test_sysinfo passed" << endl;
}

static void test_hex_dump() {
  setup();
  string path = TEST_DIR + "/test.bin";
  // Bytes: 0x41 0x42 0x43 0x00 0xFF
  write_file(path, string("ABC", 3) + string("\0\377", 2));

  string result = hex_dump(path, "");
  assert(result.find("00000000: ") != string::npos);
  assert(result.find("41 42 43 00 FF") != string::npos);
  // Non-printable bytes render as '.' in the ASCII column
  assert(result.find("ABC..") != string::npos);

  cleanup();
  cout << "test_hex_dump passed" << endl;
}

//
// The ASCII column shows printable bytes as themselves and '.' for control
// bytes, rather than repeating the hex column
//
static void test_hex_ascii_column() {
  setup();
  string path = TEST_DIR + "/ascii.bin";
  // 'A' LF '.' 'C' TAB '~'
  write_file(path, "A\n.C\t~");

  string result = hex_dump(path, "");
  assert(result.find("41 0A 2E 43 09 7E") != string::npos);
  // Every non-printable collapses to exactly one '.', so LF and TAB each become
  // a dot: 'A' LF '.' 'C' TAB '~' renders as "A..C.~", six characters.
  assert(result.find("A..C.~") != string::npos);

  cleanup();
  cout << "test_hex_ascii_column passed" << endl;
}

static void test_hex_dump_offset() {
  setup();
  string path = TEST_DIR + "/test2.bin";
  {
    ofstream f(path, ios::binary);
    const char data[] = {'X', 'Y', 'Z'};
    f.write(data, 3);
  }

  string result = hex_dump(path, "1 2");  // offset=1, length=2
  assert(result.find("59") != string::npos);  // 'Y'
  assert(result.find("5A") != string::npos);  // 'Z'
  assert(result.find("58") == string::npos);  // 'X' should not appear

  cleanup();
  cout << "test_hex_dump_offset passed" << endl;
}

static void test_hex_missing() {
  string result = hex_dump("/tmp/hali_nonexistent_xyz", "");
  assert(result.find("ERROR") != string::npos);
  cout << "test_hex_missing passed" << endl;
}

void sysinfo_test() {
  test_stat_file();
  test_stat_no_trailing_newline();
  test_stat_ends_with_whitespace();
  test_stat_blank_lines();
  test_stat_single_newline();
  test_stat_crlf();
  test_stat_empty_file();
  test_stat_missing();
  test_stat_directory();
  test_sysinfo();
  test_hex_dump();
  test_hex_ascii_column();
  test_hex_dump_offset();
  test_hex_missing();
  cout << "\nAll sysinfo tests passed!\n" << endl;
}
