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
#include <sstream>
#include <chrono>
#include <functional>
#include <vector>
#define private public
#define protected public
#include "strata/strata_engine.h"
#undef private
#undef protected
using namespace std;
#define RUN_TEST(name) do {                         \
    std::cout << "Running " << #name << "... ";     \
    try { name(); std::cout << "PASSED\n"; }        \
    catch (const std::exception& e) {               \
      std::cout << "FAILED: " << e.what() << "\n";  \
    }                                               \
  } while(0)
// ---------------------------------------------------------------------------
// Tests exercise the protocol parsing methods via the public interface.
// Since StrataEngine spawns a child process, we test what we can
// without a running Strata binary: config loading and basic state.
// ---------------------------------------------------------------------------
static void test_default_state() {
  StrataEngine eng;
  assert(eng.last_error() != nullptr);
  assert(string(eng.last_error()).empty() && "no error initially");
}
static void test_config_load_missing() {
  StrataEngine eng;
  ModelLoad load;
  load.model_path = "/tmp/nonexistent_strata_cfg_xyz.json";
  bool ok = eng.load_model(load);
  assert(!ok && "should fail for missing config");
  assert(string(eng.last_error()).find("config load failed") != string::npos);
}
static void test_set_sampling() {
  StrataEngine eng;
  eng.set_temperature(0.8f);
  eng.set_top_k(40);
  eng.set_top_p(0.9f);
  eng.set_min_p(0.05f);
  eng.set_penalty_repeat(1.2f);
  eng.set_penalty_freq(0.5f);
  eng.set_penalty_present(0.3f);
  eng.set_penalty_last_n(128);
  eng.set_seed(42);
  eng.set_max_tokens(256);
  // No crash = pass
}
static void test_add_stop() {
  StrataEngine eng;
  eng.add_stop("\n\n");
  eng.add_stop("END");
  // No crash = pass
}
static void test_capabilities() {
  StrataEngine eng;
  assert(!eng.supports_rag() && "strata should not support RAG");
  assert(!eng.supports_mtp_tuning() && "strata should not support MTP");
  assert(!eng.supports_kv_control() && "strata should not support KV control");
}
static void test_build_gen_line_space_separator() {
  StrataEngine eng;
  eng.set_max_tokens(128);
  eng.set_temperature(0.7f);
  eng._prompt_tokens = {101, 202, 303};
  std::string line = eng.build_gen_line();
  // Must start with "GEN 128"
  assert(line.rfind("GEN 128", 0) == 0 && "should start with GEN 128");
  // Must contain " temperature=0.7"
  assert(line.find(" temperature=0.7") != string::npos &&
         "should contain temperature param");
  // The space separator: after all params, there must be a space before token IDs
  // Find the token list "101,202,303" and verify it's preceded by a space
  size_t tok_pos = line.find("101,202,303");
  assert(tok_pos != string::npos && "should contain token IDs");
  assert(tok_pos > 0 && line[tok_pos - 1] == ' ' &&
         "token IDs must be preceded by a space separator");
}
static void test_build_gen_line_default_params() {
  StrataEngine eng;
  eng.set_max_tokens(64);
  // All defaults: temp=1.0, top_p=0.95, top_k=20, min_p=0, no penalties, seed=0
  eng._prompt_tokens = {42};
  std::string line = eng.build_gen_line();
  // Should be "GEN 64 42" (space then token, no params)
  assert(line == "GEN 64 42" &&
         "default params should produce 'GEN 64 42', got: " + line);
}
// ---------------------------------------------------------------------------
// Runner
// ---------------------------------------------------------------------------
void run_strata_engine_tests() {
  std::cout << "\n=== Strata Engine Tests ===\n";
  RUN_TEST(test_default_state);
  RUN_TEST(test_config_load_missing);
  RUN_TEST(test_set_sampling);
  RUN_TEST(test_add_stop);
  RUN_TEST(test_capabilities);
  RUN_TEST(test_build_gen_line_space_separator);
  RUN_TEST(test_build_gen_line_default_params);
}
