// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include <cassert>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <functional>
#include <sys/wait.h>
#include <unistd.h>

#include "logging.h"

//
// Hali Test Protocol (HTP) v1
//
// This test runner emits a standardized line-based protocol so that
// build.cpp (or any external tool) can parse results generically.
//
// Format:
//   PASS <test_name>
//   FAIL <test_name> <message>
//
// Lines starting with # are comments. All other lines are informational.
// Counting and summary are handled by build.cpp.
//

static int g_failures = 0;

//
// Run a single test function, emitting HTP result line.
//
static void run_htp_test(const std::string &name, const std::function<void()> &fn) {
  try {
    fn();
    std::cout << "PASS " << name << "\n";
  } catch (const std::exception &e) {
    std::cout << "FAIL " << name << " " << e.what() << "\n";
    g_failures++;
  } catch (...) {
    std::cout << "FAIL " << name << " unknown exception\n";
    g_failures++;
  }
}
// Meta-test: verify that assert() is actually active in this build.
// Forks a child that calls assert(false). If the child is killed by
// SIGABRT, assertions are enabled (build is correct). If the child
// exits normally, NDEBUG was defined and the build settings are wrong.
//
static void assert_meta_test() {
  pid_t pid = fork();
  if (pid == 0) {
    // Child: assert(false) should abort us if assertions are active.
    assert(false);
    // If we reach here, assert() was compiled out.
    _exit(0);
  }
  int status = 0;
  waitpid(pid, &status, 0);
  if (WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT) {
    return; // assert is active - build is correct
  }
  throw std::runtime_error("assert is disabled (NDEBUG) - build settings are wrong");
}

void assert_meta_test();
// Forward declarations
void file_test();
void graph_test();
void string_utils_test();
void mcp_format_test();
void sha1_test();
void utf8_test();
void agent_utils_test();
void input_test();
void run_allowed_test();
void curl_test();
void mtp_adaptive_test();
void logging_filter_test();
void replace_test();
void build_test();
void table_test();
void usage_log_test();
void suffix_drafter_test();
void audio_test();
void config_test();
void audit_test();
void think_parser_test();
void planner_test();
void sysinfo_test();
void git_tool_test();
void music_project_test();
void rag_test();
void zim_util_test();
void knowledge_test();
void gui_test();
void tui_progress_test();
void llama_iter_test();
void muse_filter_test();
void line_edit_test();
void run_pom_tests();
void security_scan_test();
void file_ext_test();
void model_scan_test();
void stats_screen_test();
void model_tune_test();
void cpu_info_test();
void patch_test();
void run_web_config_tests();
void skills_generated_test();
void run_web_engine_tests();
void run_web_http_tests();
void run_basalt_config_tests();
void run_basalt_pipe_tests();
void run_basalt_stop_matcher_tests();
void run_basalt_chat_template_tests();

int main() {
  log_open_console();

  std::cout << "# Hali Test Protocol v1\n";
  std::cout << "# Running hali unit tests\n\n";

  run_htp_test("assert_meta", assert_meta_test);
  run_htp_test("file", file_test);
  run_htp_test("graph", graph_test);
  run_htp_test("string_utils", string_utils_test);
  run_htp_test("mcp_format", mcp_format_test);
  run_htp_test("sha1", sha1_test);
  run_htp_test("utf8", utf8_test);
  run_htp_test("agent_utils", agent_utils_test);
  run_htp_test("input", input_test);
  run_htp_test("run_allowed", run_allowed_test);
  run_htp_test("curl", curl_test);
  run_htp_test("mtp_adaptive", mtp_adaptive_test);
  run_htp_test("logging_filter", logging_filter_test);
  run_htp_test("replace", replace_test);
  run_htp_test("config", config_test);
  run_htp_test("audit", audit_test);
  run_htp_test("build", build_test);
  run_htp_test("table", table_test);
  run_htp_test("usage_log", usage_log_test);
  run_htp_test("suffix_drafter", suffix_drafter_test);
  run_htp_test("audio", audio_test);
  run_htp_test("think_parser", think_parser_test);
  run_htp_test("planner", planner_test);
  run_htp_test("sysinfo", sysinfo_test);
  run_htp_test("git_tool", git_tool_test);
  run_htp_test("music_project", music_project_test);
  run_htp_test("rag", rag_test);
  run_htp_test("zim_util", zim_util_test);
  run_htp_test("knowledge", knowledge_test);
  run_htp_test("tui_progress", tui_progress_test);
  run_htp_test("gui", gui_test);
  run_htp_test("llama_iter", llama_iter_test);
  run_htp_test("muse_filter", muse_filter_test);
  run_htp_test("line_edit", line_edit_test);
  run_htp_test("pom", run_pom_tests);
  run_htp_test("security_scan", security_scan_test);
  run_htp_test("file_ext", file_ext_test);
  run_htp_test("model_scan", model_scan_test);
  run_htp_test("stats_screen", stats_screen_test);
  run_htp_test("model_tune", model_tune_test);
  run_htp_test("web_config", run_web_config_tests);
  run_htp_test("web_engine", run_web_engine_tests);
  run_htp_test("web_http", run_web_http_tests);
  run_htp_test("patch", patch_test);
  run_htp_test("skills_generated", skills_generated_test);
  run_htp_test("basalt_config", run_basalt_config_tests);
  run_htp_test("basalt_pipe", run_basalt_pipe_tests);
  run_htp_test("basalt_stop_matcher", run_basalt_stop_matcher_tests);
  run_htp_test("basalt_chat_template", run_basalt_chat_template_tests);

  return g_failures ? 1 : 0;
}
