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
#include <fstream>
#include <filesystem>
#include <sstream>
#include <cctype>

#include "line_edit.h"

namespace fs = std::filesystem;
using namespace std;

#define RUN_TEST(name) do {                         \
    std::cout << "Running " << #name << "... ";     \
    try { name(); std::cout << "PASSED\n"; }        \
    catch (const std::exception& e) {               \
      std::cout << "FAILED: " << e.what() << "\n";  \
    }                                               \
  } while(0)

static const string SANDBOX = "/tmp/hali_test_line_edit_sandbox";

static void setup_sandbox() {
  fs::remove_all(SANDBOX);
  fs::create_directories(SANDBOX);
}

static void teardown_sandbox() {
  fs::remove_all(SANDBOX);
}

static void write_test_pom(const string &path) {
  ofstream out(path);
  out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      << "<project xmlns=\"http://maven.apache.org/POM/4.0.0\">\n"
      << "  <modelVersion>4.0.0</modelVersion>\n"
      << "  <groupId>com.example</groupId>\n"
      << "  <artifactId>test-app</artifactId>\n"
      << "  <version>1.0-SNAPSHOT</version>\n"
      << "  <packaging>jar</packaging>\n"
      << "  <properties>\n"
      << "    <maven.compiler.source>17</maven.compiler.source>\n"
      << "    <maven.compiler.target>17</maven.compiler.target>\n"
      << "  </properties>\n"
      << "</project>\n";
}

static string read_test_file(const string &path) {
  ifstream in(path);
  ostringstream oss;
  oss << in.rdbuf();
  return oss.str();
}

//
// read tests
//

static void test_read_full_file() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  string result = line_edit_exec(SANDBOX, "read", "pom.xml");
  assert(result.find("OK") == 0);
  assert(result.find("1:") != string::npos);
  assert(result.find("<?xml") != string::npos);
  assert(result.find("11:") != string::npos);
  assert(result.find("</project>") != string::npos);
  teardown_sandbox();
}

static void test_read_range() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  string result = line_edit_exec(SANDBOX, "read", "pom.xml 3,5");
  assert(result.find("OK") == 0);
  assert(result.find("3:") != string::npos);
  assert(result.find("<modelVersion>4.0.0</modelVersion>") != string::npos);
  assert(result.find("<groupId>com.example</groupId>") != string::npos);
  assert(result.find("<artifactId>test-app</artifactId>") != string::npos);
  // Should NOT contain line 1 content
  assert(result.find("<?xml") == string::npos);
  // Should NOT contain line 6 content
  assert(result.find("<version>1.0-SNAPSHOT</version>") == string::npos);
  teardown_sandbox();
}

static void test_read_out_of_range() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  string result = line_edit_exec(SANDBOX, "read", "pom.xml 1,99");
  assert(result.find("ERROR") == 0);
  teardown_sandbox();
}

static void test_read_missing_file() {
  setup_sandbox();

  string result = line_edit_exec(SANDBOX, "read", "nonexistent.xml");
  assert(result.find("ERROR") == 0);
  assert(result.find("not found") != string::npos);
  teardown_sandbox();
}

//
// write tests
//

static void test_write_replace_line() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  string result = line_edit_exec(SANDBOX, "write",
    "pom.xml 4 <groupId>com.neworg</groupId>");
  assert(result.find("OK") == 0);
  assert(result.find("replaced") != string::npos);

  string content = read_test_file(SANDBOX + "/pom.xml");
  assert(content.find("<groupId>com.neworg</groupId>") != string::npos);
  assert(content.find("<groupId>com.example</groupId>") == string::npos);
  teardown_sandbox();
}

static void test_write_preserves_indentation() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  // Line 8 is "    <maven.compiler.source>17</maven.compiler.source>"
  string result = line_edit_exec(SANDBOX, "write",
    "pom.xml 8     <maven.compiler.source>21</maven.compiler.source>");
  assert(result.find("OK") == 0);

  string content = read_test_file(SANDBOX + "/pom.xml");
  assert(content.find("    <maven.compiler.source>21</maven.compiler.source>") != string::npos);
  teardown_sandbox();
}

static void test_write_strips_surrounding_quotes() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  // Quotes around the content should be stripped, not written to the file.
  string result = line_edit_exec(SANDBOX, "write",
    "pom.xml 4 \"<groupId>com.neworg</groupId>\"");
  assert(result.find("OK") == 0);

  string content = read_test_file(SANDBOX + "/pom.xml");
  assert(content.find("<groupId>com.neworg</groupId>") != string::npos);
  // Ensure no literal quotes were written
  assert(content.find("\"<groupId>") == string::npos);
  teardown_sandbox();
}

static void test_write_unquoted_content_unchanged() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  // Content without surrounding quotes should pass through as-is.
  string result = line_edit_exec(SANDBOX, "write",
    "pom.xml 4 <groupId>com.neworg</groupId>");
  assert(result.find("OK") == 0);

  string content = read_test_file(SANDBOX + "/pom.xml");
  assert(content.find("<groupId>com.neworg</groupId>") != string::npos);
  teardown_sandbox();
}


static void test_write_unescapes_quoted_content() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  string result = line_edit_exec(SANDBOX, "write",
    "pom.xml 4 \"hello \\\"world\\\" \\\\n\\\"");
  assert(result.find("OK") == 0);

  string content = read_test_file(SANDBOX + "/pom.xml");
  assert(content.find("hello \"world\" \\n") != string::npos);
  teardown_sandbox();
}

static void test_write_out_of_range() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  string result = line_edit_exec(SANDBOX, "write",
    "pom.xml 99 some content");
  assert(result.find("ERROR") == 0);
  assert(result.find("out of range") != string::npos);
  teardown_sandbox();
}
// An empty file has no lines to replace. The old code reported "out of range
// (1-0)" which describes a range of negative width; the fix says plainly that
// the file is empty.
static void test_write_empty_file() {
  setup_sandbox();
  {
    ofstream out(SANDBOX + "/empty.txt");
    // 0-byte file
  }

  string result = line_edit_exec(SANDBOX, "write", "empty.txt 1 hello");
  assert(result.find("ERROR") == 0);
  assert(result.find("empty") != string::npos);
  // The nonsensical "(1-0)" range must not appear.
  assert(result.find("(1-0)") == string::npos);
  teardown_sandbox();
}

static void test_write_returns_context() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  string result = line_edit_exec(SANDBOX, "write",
    "pom.xml 4 <groupId>com.neworg</groupId>");
  assert(result.find("OK") == 0);
  // Should show surrounding context with line numbers
  assert(result.find("3:") != string::npos);
  assert(result.find("4:") != string::npos);
  assert(result.find("5:") != string::npos);
  teardown_sandbox();
}

//
// insert tests
//

static void test_insert_before_line() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  // Insert before line 11 (</project>)
  string result = line_edit_exec(SANDBOX, "insert",
    "pom.xml 11   <description>A test project</description>");
  assert(result.find("OK") == 0);
  assert(result.find("inserted") != string::npos);

  string content = read_test_file(SANDBOX + "/pom.xml");
  assert(content.find("<description>A test project</description>") != string::npos);
  // File should now have 13 lines (12 original + 1 inserted)
  istringstream ss(content);
  string line;
  int count = 0;
  while (getline(ss, line)) count++;
  assert(count == 13);
  teardown_sandbox();
}

static void test_insert_at_end() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  // Insert at line 12 (after last line 11)
  string result = line_edit_exec(SANDBOX, "insert",
    "pom.xml 12 <new-line/>");
  assert(result.find("OK") == 0);

  string content = read_test_file(SANDBOX + "/pom.xml");
  assert(content.find("<new-line/>") != string::npos);
  teardown_sandbox();
}

static void test_insert_out_of_range() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  string result = line_edit_exec(SANDBOX, "insert",
    "pom.xml 99 some content");
  assert(result.find("ERROR") == 0);
  assert(result.find("out of range") != string::npos);
  teardown_sandbox();
}

//
// delete tests
//

static void test_delete_single_line() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  string result = line_edit_exec(SANDBOX, "delete", "pom.xml 7,7");
  assert(result.find("OK") == 0);
  assert(result.find("deleted") != string::npos);

  string content = read_test_file(SANDBOX + "/pom.xml");
  assert(content.find("<packaging>jar</packaging>") == string::npos);
  teardown_sandbox();
}

static void test_delete_range() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  // Delete lines 7-10 (packaging + properties block)
  string result = line_edit_exec(SANDBOX, "delete", "pom.xml 7,10");
  assert(result.find("OK") == 0);
  assert(result.find("deleted") != string::npos);

  string content = read_test_file(SANDBOX + "/pom.xml");
  assert(content.find("<packaging>") == string::npos);
  assert(content.find("<properties>") == string::npos);
  assert(content.find("</project>") != string::npos);
  teardown_sandbox();
}

static void test_delete_out_of_range() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  string result = line_edit_exec(SANDBOX, "delete", "pom.xml 1,99");
  assert(result.find("ERROR") == 0);
  teardown_sandbox();
}
// After deleting a line, the context window should show at most 5 numbered
// lines (the centre position ± 2). A previous bug double-padded the range,
// producing 8 lines.
static void test_delete_context_window_size() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  // Delete line 6 from the 12-line file.
  string result = line_edit_exec(SANDBOX, "delete", "pom.xml 6");
  assert(result.find("OK") == 0);

  // Count numbered lines in the output (format: "   N: content").
  int numbered = 0;
  istringstream ss(result);
  string line;
  while (getline(ss, line)) {
    if (line.size() >= 6 && isdigit(line[0]) && isdigit(line[1]) &&
        isdigit(line[2]) && isdigit(line[3]) && line[4] == ':') {
      numbered++;
    }
  }
  assert(numbered <= 5);
  teardown_sandbox();
}

//
// copy/paste tests
//

static void test_copy_and_paste() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  // Copy lines 3-5
  string result = line_edit_exec(SANDBOX, "copy", "pom.xml 3,5");
  assert(result.find("OK") == 0);
  assert(result.find("copied") != string::npos);

  // Paste at line 11 (before </project>)
  result = line_edit_exec(SANDBOX, "paste", "pom.xml 11");
  assert(result.find("OK") == 0);
  assert(result.find("pasted") != string::npos);

  string content = read_test_file(SANDBOX + "/pom.xml");
  // Should have duplicate groupId/artifactId/version
  assert(content.find("<groupId>com.example</groupId>") != string::npos);
  // Count occurrences
  int count = 0;
  size_t pos = 0;
  while ((pos = content.find("<groupId>", pos)) != string::npos) {
    count++;
    pos++;
  }
  assert(count == 2);
  teardown_sandbox();
}

static void test_cut_and_paste() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  // Cut lines 7-10
  string result = line_edit_exec(SANDBOX, "cut", "pom.xml 7,10");
  assert(result.find("OK") == 0);
  assert(result.find("cut") != string::npos);

  // File should no longer have those lines
  string content = read_test_file(SANDBOX + "/pom.xml");
  assert(content.find("<packaging>") == string::npos);
  assert(content.find("<properties>") == string::npos);

  // Paste at line 6 (after version)
  result = line_edit_exec(SANDBOX, "paste", "pom.xml 6");
  assert(result.find("OK") == 0);
  assert(result.find("pasted") != string::npos);

  content = read_test_file(SANDBOX + "/pom.xml");
  assert(content.find("<packaging>jar</packaging>") != string::npos);
  assert(content.find("<properties>") != string::npos);
  teardown_sandbox();
}

//
// copy/cut range regression tests
//

// Copy and cut must buffer ONLY the requested slice. A previous bug ignored
// start/end and loaded every line of the file, so paste() silently duplicated
// the whole file. The earlier copy tests only asserted "contains", which is
// why they passed despite the bug, so these pin the slice size down exactly.
static void test_copy_buffers_only_requested_range() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");
  line_edit_exec(SANDBOX, "clear", "");

  // pom.xml has 12 lines; copy just lines 4-5.
  string result = line_edit_exec(SANDBOX, "copy", "pom.xml 4,5");
  assert(result.find("OK") == 0);
  assert(result.find("copied 2 line(s)") != string::npos);

  string shown = line_edit_exec(SANDBOX, "show", "");
  assert(shown.find("Buffer (2 lines):") != string::npos);
  // The requested slice is present.
  assert(shown.find("<groupId>") != string::npos);
  assert(shown.find("<artifactId>") != string::npos);
  // Everything outside the slice must be absent.
  assert(shown.find("<?xml") == string::npos);
  assert(shown.find("<modelVersion>") == string::npos);
  assert(shown.find("<version>") == string::npos);
  teardown_sandbox();
}

static void test_copy_range_does_not_duplicate_file_on_paste() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");
  line_edit_exec(SANDBOX, "clear", "");

  // Copy 3 lines and paste them back into the same file.
  assert(line_edit_exec(SANDBOX, "copy", "pom.xml 3,5").find("OK") == 0);
  assert(line_edit_exec(SANDBOX, "paste", "pom.xml 12").find("OK") == 0);

  // 12 original lines + 3 pasted = 15, not 24.
  string content = read_test_file(SANDBOX + "/pom.xml");
  istringstream ss(content);
  string line;
  int count = 0;
  while (getline(ss, line)) {
    count++;
  }
  assert(count == 15);
  teardown_sandbox();
}

static void test_cut_buffers_only_requested_range() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");
  line_edit_exec(SANDBOX, "clear", "");

  // Cut lines 7-10 out of the 12-line file.
  string result = line_edit_exec(SANDBOX, "cut", "pom.xml 7,10");
  assert(result.find("OK") == 0);
  assert(result.find("cut 4 line(s)") != string::npos);

  // The buffer holds just those 4 lines.
  string shown = line_edit_exec(SANDBOX, "show", "");
  assert(shown.find("Buffer (4 lines):") != string::npos);
  assert(shown.find("<?xml") == string::npos);

  // The file lost exactly 4 lines.
  string content = read_test_file(SANDBOX + "/pom.xml");
  istringstream ss(content);
  string line;
  int count = 0;
  while (getline(ss, line)) {
    count++;
  }
  assert(count == 8);
  teardown_sandbox();
}

static void test_paste_empty_buffer() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  // Clear first
  line_edit_exec(SANDBOX, "clear", "");

  string result = line_edit_exec(SANDBOX, "paste", "pom.xml 5");
  assert(result.find("ERROR") == 0);
  assert(result.find("empty") != string::npos);
  teardown_sandbox();
}

//
// show/clear tests
//

static void test_show_empty() {
  setup_sandbox();
  line_edit_exec(SANDBOX, "clear", "");

  string result = line_edit_exec(SANDBOX, "show", "");
  assert(result.find("empty") != string::npos);
  teardown_sandbox();
}

static void test_show_with_content() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  line_edit_exec(SANDBOX, "copy", "pom.xml 4,5");
  string result = line_edit_exec(SANDBOX, "show", "");
  assert(result.find("<groupId>") != string::npos);
  assert(result.find("<artifactId>") != string::npos);
  teardown_sandbox();
}

static void test_clear() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  line_edit_exec(SANDBOX, "copy", "pom.xml 3,4");
  string result = line_edit_exec(SANDBOX, "clear", "");
  assert(result.find("cleared") != string::npos);

  result = line_edit_exec(SANDBOX, "show", "");
  assert(result.find("empty") != string::npos);
  teardown_sandbox();
}

//
// edge cases
//

static void test_single_line_file() {
  setup_sandbox();
  {
    ofstream out(SANDBOX + "/single.txt");
    out << "hello\n";
  }

  string result = line_edit_exec(SANDBOX, "read", "single.txt");
  assert(result.find("OK") == 0);
  assert(result.find("1: hello") != string::npos);

  result = line_edit_exec(SANDBOX, "write", "single.txt 1 world");
  assert(result.find("OK") == 0);

  string content = read_test_file(SANDBOX + "/single.txt");
  assert(content == "world\n");
  teardown_sandbox();
}

static void test_unknown_command() {
  setup_sandbox();

  string result = line_edit_exec(SANDBOX, "bogus", "");
  assert(result.find("ERROR") == 0);
  assert(result.find("unknown") != string::npos);
  teardown_sandbox();
}

static void test_outside_sandbox() {
  setup_sandbox();

  string result = line_edit_exec(SANDBOX, "read", "../../etc/passwd");
  assert(result.find("ERROR") == 0);
  assert(result.find("outside sandbox") != string::npos);
  teardown_sandbox();
}

//
// XML indentation preservation
//

static void test_xml_2space_indent_preserved() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  // Write a new line with correct 2-space indentation
  string result = line_edit_exec(SANDBOX, "write",
    "pom.xml 6   <name>test-app</name>");
  assert(result.find("OK") == 0);

  string content = read_test_file(SANDBOX + "/pom.xml");
  // Verify the line has exactly 2 spaces of indentation
  istringstream ss(content);
  string line;
  int n = 0;
  while (getline(ss, line)) {
    n++;
    if (n == 6) {
      assert(line == "  <name>test-app</name>");
    }
  }
  teardown_sandbox();
}

static void test_no_tabs_in_output() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  string result = line_edit_exec(SANDBOX, "read", "pom.xml");
  assert(result.find("\t") == string::npos);
  teardown_sandbox();
}

//
// bare line-number shorthand (N is accepted wherever N,M was required)
//

static int count_lines(const string &path) {
  ifstream in(path);
  int n = 0;
  string line;
  while (getline(in, line)) {
    n++;
  }
  return n;
}

// A positional argument that used to require "N,M" must also accept a bare "N".
// The shorthand has to mean exactly the same thing as the explicit single-line
// range, so these tests assert the resulting line counts rather than just that
// the call returned OK.
static void test_bare_line_number_shorthand() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");
  line_edit_exec(SANDBOX, "clear", "");

  string result = line_edit_exec(SANDBOX, "copy", "pom.xml 4");
  assert(result.find("OK") == 0);
  assert(result.find("copied 1 line(s)") != string::npos);

  string shown = line_edit_exec(SANDBOX, "show", "");
  assert(shown.find("Buffer (1 lines):") != string::npos);
  assert(shown.find("<groupId>com.example</groupId>") != string::npos);
  assert(shown.find("<artifactId>") == string::npos);

  // A copy must not have touched the file.
  assert(count_lines(SANDBOX + "/pom.xml") == 12);
  teardown_sandbox();
}

static void test_delete_bare_line_number() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  string result = line_edit_exec(SANDBOX, "delete", "pom.xml 7");
  assert(result.find("OK") == 0);
  assert(result.find("deleted 1 line(s)") != string::npos);

  string content = read_test_file(SANDBOX + "/pom.xml");
  assert(content.find("<packaging>jar</packaging>") == string::npos);
  assert(count_lines(SANDBOX + "/pom.xml") == 11);
  teardown_sandbox();
}

static void test_cut_bare_line_number() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");
  line_edit_exec(SANDBOX, "clear", "");

  string result = line_edit_exec(SANDBOX, "cut", "pom.xml 7");
  assert(result.find("OK") == 0);
  assert(result.find("cut 1 line(s)") != string::npos);

  string shown = line_edit_exec(SANDBOX, "show", "");
  assert(shown.find("Buffer (1 lines):") != string::npos);
  assert(shown.find("<packaging>") != string::npos);
  assert(shown.find("<?xml") == string::npos);
  assert(count_lines(SANDBOX + "/pom.xml") == 11);
  teardown_sandbox();
}

static void test_read_bare_line_number() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  string result = line_edit_exec(SANDBOX, "read", "pom.xml 4");
  assert(result.find("OK") == 0);
  assert(result.find("<groupId>com.example</groupId>") != string::npos);
  // Only line 4 - the neighbours must not leak into the output.
  assert(result.find("<modelVersion>") == string::npos);
  assert(result.find("<artifactId>") == string::npos);
  // Line numbering is preserved even for a one-line read.
  assert(result.find("4:") != string::npos);
  teardown_sandbox();
}

//
// write/insert with a range token
//

static void test_write_range_replacement() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  // Replace lines 8-11 (the whole <properties> block) with one line.
  string result = line_edit_exec(SANDBOX, "write",
                                 "pom.xml 8,11   <properties/>");
  assert(result.find("OK") == 0);
  assert(result.find("replaced 4 lines 8-11") != string::npos);

  string content = read_test_file(SANDBOX + "/pom.xml");
  assert(content.find("  <properties/>") != string::npos);
  assert(content.find("<maven.compiler.source>") == string::npos);
  assert(content.find("</properties>") == string::npos);
  // 12 - 4 removed + 1 added = 9.
  assert(count_lines(SANDBOX + "/pom.xml") == 9);
  teardown_sandbox();
}

static void test_write_single_line_unchanged() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  string result = line_edit_exec(SANDBOX, "write",
                                 "pom.xml 4 <groupId>com.neworg</groupId>");
  assert(result.find("OK") == 0);
  // The single-line wording must not have changed shape.
  assert(result.find("replaced line 4") != string::npos);

  string content = read_test_file(SANDBOX + "/pom.xml");
  assert(content.find("<groupId>com.neworg</groupId>") != string::npos);
  assert(count_lines(SANDBOX + "/pom.xml") == 12);
  teardown_sandbox();
}

static void test_insert_before_range_start() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  // A range anchors the insert on its start, so 5,7 inserts at line 5.
  string result = line_edit_exec(SANDBOX, "insert",
                                 "pom.xml 5,7   <description>z</description>");
  assert(result.find("OK") == 0);
  assert(result.find("inserted at line 5") != string::npos);

  istringstream ss(read_test_file(SANDBOX + "/pom.xml"));
  string line;
  int n = 0;
  while (getline(ss, line)) {
    n++;
    if (n == 5) {
      assert(line == "  <description>z</description>");
    }
  }
  assert(n == 13);
  teardown_sandbox();
}

//
// malformed line tokens
//

// std::stoi throws on non-numeric input. Every subcommand must report an
// error instead, so a typo can't take the process down.
static void test_invalid_range_token() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  assert(line_edit_exec(SANDBOX, "delete", "pom.xml abc").find("ERROR") == 0);
  assert(line_edit_exec(SANDBOX, "copy", "pom.xml 4,x").find("ERROR") == 0);
  assert(line_edit_exec(SANDBOX, "read", "pom.xml 1,-").find("ERROR") == 0);
  assert(line_edit_exec(SANDBOX, "write", "pom.xml abc oops").find("ERROR") == 0);
  assert(line_edit_exec(SANDBOX, "insert", "pom.xml abc oops").find("ERROR") == 0);
  assert(line_edit_exec(SANDBOX, "paste", "pom.xml abc").find("ERROR") == 0);

  // The file must be untouched by all of those.
  assert(count_lines(SANDBOX + "/pom.xml") == 12);
  teardown_sandbox();
}
// parse_int_token quotes the rejected token, so "paste pom.xml abc" must
// report 'abc' in the error message, not just a bare "expected a line number".
static void test_paste_error_includes_token() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  string result = line_edit_exec(SANDBOX, "paste", "pom.xml abc");
  assert(result.find("ERROR") == 0);
  // The error must name the offending token.
  assert(result.find("'abc'") != string::npos);
  teardown_sandbox();
}

static void test_huge_line_number_rejected() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  // 99999999999 overflows a 32-bit int; it must be reported, not truncated.
  string result = line_edit_exec(SANDBOX, "delete", "pom.xml 99999999999");
  assert(result.find("ERROR") == 0);
  teardown_sandbox();
}

//
// missing-argument diagnostics
//

// Each parser used to blame the file whenever the file token was present but a
// later argument was not, which sent callers off to "fix" the wrong token. The
// message must name the argument that is actually missing.
static void test_missing_line_range_message() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  // A bare filename supplies the file, so the omission is the line range.
  assert(line_edit_exec(SANDBOX, "copy", "pom.xml").find("missing line range") != string::npos);
  assert(line_edit_exec(SANDBOX, "cut", "pom.xml").find("missing line range") != string::npos);
  assert(line_edit_exec(SANDBOX, "delete", "pom.xml").find("missing line range") != string::npos);

  // With no argument at all the file really is the omission.
  assert(line_edit_exec(SANDBOX, "copy", "").find("missing file argument") != string::npos);

  assert(count_lines(SANDBOX + "/pom.xml") == 12);
  teardown_sandbox();
}

static void test_missing_line_number_message() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");

  // Same for write/insert/paste: the line number is what's missing.
  assert(line_edit_exec(SANDBOX, "write", "pom.xml").find("missing line number") != string::npos);
  assert(line_edit_exec(SANDBOX, "insert", "pom.xml").find("missing line number") != string::npos);
  assert(line_edit_exec(SANDBOX, "paste", "pom.xml").find("missing line number") != string::npos);

  assert(line_edit_exec(SANDBOX, "write", "").find("missing file argument") != string::npos);
  assert(line_edit_exec(SANDBOX, "paste", "").find("missing file argument") != string::npos);

  assert(count_lines(SANDBOX + "/pom.xml") == 12);
  teardown_sandbox();
}

static void test_missing_line_content_message() {
  setup_sandbox();
  write_test_pom(SANDBOX + "/pom.xml");
  string before = read_test_file(SANDBOX + "/pom.xml");

  // A line number on its own leaves the value to write unaccounted for.
  assert(line_edit_exec(SANDBOX, "write", "pom.xml 4").find("missing line content") != string::npos);
  assert(line_edit_exec(SANDBOX, "insert", "pom.xml 4").find("missing line content") != string::npos);

  assert(read_test_file(SANDBOX + "/pom.xml") == before);
  teardown_sandbox();
}

void line_edit_test() {
  cout << "=== Running TOOL:LINE_EDIT Unit Tests ===\n\n";

  RUN_TEST(test_read_full_file);
  RUN_TEST(test_read_range);
  RUN_TEST(test_read_out_of_range);
  RUN_TEST(test_read_missing_file);
  RUN_TEST(test_write_replace_line);
  RUN_TEST(test_write_preserves_indentation);
  RUN_TEST(test_write_strips_surrounding_quotes);
  RUN_TEST(test_write_unquoted_content_unchanged);
  RUN_TEST(test_write_unescapes_quoted_content);
  RUN_TEST(test_write_out_of_range);
  RUN_TEST(test_write_empty_file);
  RUN_TEST(test_write_returns_context);
  RUN_TEST(test_insert_before_line);
  RUN_TEST(test_insert_at_end);
  RUN_TEST(test_insert_out_of_range);
  RUN_TEST(test_delete_single_line);
  RUN_TEST(test_delete_range);
  RUN_TEST(test_delete_out_of_range);
  RUN_TEST(test_delete_context_window_size);
  RUN_TEST(test_copy_and_paste);
  RUN_TEST(test_cut_and_paste);
  RUN_TEST(test_copy_buffers_only_requested_range);
  RUN_TEST(test_copy_range_does_not_duplicate_file_on_paste);
  RUN_TEST(test_cut_buffers_only_requested_range);
  RUN_TEST(test_paste_empty_buffer);
  RUN_TEST(test_show_empty);
  RUN_TEST(test_show_with_content);
  RUN_TEST(test_clear);
  RUN_TEST(test_single_line_file);
  RUN_TEST(test_unknown_command);
  RUN_TEST(test_outside_sandbox);
  RUN_TEST(test_xml_2space_indent_preserved);
  RUN_TEST(test_no_tabs_in_output);
  RUN_TEST(test_bare_line_number_shorthand);
  RUN_TEST(test_delete_bare_line_number);
  RUN_TEST(test_cut_bare_line_number);
  RUN_TEST(test_read_bare_line_number);
  RUN_TEST(test_write_range_replacement);
  RUN_TEST(test_write_single_line_unchanged);
  RUN_TEST(test_insert_before_range_start);
  RUN_TEST(test_invalid_range_token);
  RUN_TEST(test_paste_error_includes_token);
  RUN_TEST(test_huge_line_number_rejected);
  RUN_TEST(test_missing_line_range_message);
  RUN_TEST(test_missing_line_number_message);
  RUN_TEST(test_missing_line_content_message);

  cout << "\n=== All TOOL:LINE_EDIT tests completed ===\n";
}
