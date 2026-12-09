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
#include "strata/strata_config.h"
using namespace std;
#define RUN_TEST(name) do {                         \
    std::cout << "Running " << #name << "... ";     \
    try { name(); std::cout << "PASSED\n"; }        \
    catch (const std::exception& e) {               \
      std::cout << "FAILED: " << e.what() << "\n";  \
    }                                               \
  } while(0)
namespace fs = std::filesystem;
// ---------------------------------------------------------------------------
// Helper: write a temp JSON config file
// ---------------------------------------------------------------------------
static string write_test_config(const string &json) {
  string path = "/tmp/hali_test_strata_config.json";
  ofstream f(path);
  f << json;
  f.close();
  return path;
}
// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------
static void test_load_valid() {
  string json = R"({
    "exe": "/usr/bin/strata-q4-lite",
    "args": "--model /tmp/test.m --max-ctx 4096",
    "tokenizer": "/tmp/tokenize",
    "model_name": "test-model",
    "arch": "qwen4"
  })";
  string path = write_test_config(json);
  StrataConfig cfg;
  string err;
  bool ok = strata_config_load(path, cfg, err);
  assert(ok && "should load valid config");
  assert(cfg.exe_path == "/usr/bin/strata-q4-lite");
  assert(cfg.args == "--model /tmp/test.m --max-ctx 4096");
  assert(cfg.tokenizer_path == "/tmp/tokenize");
  assert(cfg.model_name == "test-model");
  assert(cfg.arch == "qwen4");
  fs::remove(path);
}
static void test_load_args_array() {
  string json = R"({
    "exe": "/usr/bin/strata-q4-lite",
    "args": [
      "--model", "/tmp/test.m",
      "--max-context", "4096",
      "--kv", "int8"
    ],
    "tokenizer": "/tmp/tokenize",
    "model_name": "test-model",
    "arch": "qwen4"
  })";
  string path = write_test_config(json);
  StrataConfig cfg;
  string err;
  bool ok = strata_config_load(path, cfg, err);
  assert(ok && "should load config with array args");
  assert(cfg.args == "--model /tmp/test.m --max-context 4096 --kv int8");
  fs::remove(path);
}
static void test_load_missing_file() {
  StrataConfig cfg;
  string err;
  bool ok = strata_config_load("/tmp/nonexistent_config_xyz.json", cfg, err);
  assert(!ok && "should fail for missing file");
  assert(!err.empty() && "should have error message");
}
static void test_load_invalid_json() {
  string path = write_test_config("not valid json {{{");
  StrataConfig cfg;
  string err;
  bool ok = strata_config_load(path, cfg, err);
  assert(!ok && "should fail for invalid JSON");
  assert(!err.empty() && "should have error message");
  fs::remove(path);
}
static void test_expand_home() {
  string result = strata_expand_home("~/test/path");
  assert(!result.empty() && "should expand ~");
  assert(result[0] == '/' && "should start with /");
  assert(result.find("~") == string::npos && "should not contain ~");
}
static void test_expand_home_no_tilde() {
  string result = strata_expand_home("/absolute/path");
  assert(result == "/absolute/path" && "should pass through absolute path");
}
static void test_component_resolution() {
  // component: references should resolve or return empty
  string result = strata_resolve_component("component:qwen4/strata-q4-lite");
  // May be empty if not installed, but should not crash
  (void)result;
}
// ---------------------------------------------------------------------------
// Runner
// ---------------------------------------------------------------------------
void run_strata_config_tests() {
  std::cout << "\n=== Strata Config Tests ===\n";
  RUN_TEST(test_load_valid);
  RUN_TEST(test_load_args_array);
  RUN_TEST(test_load_missing_file);
  RUN_TEST(test_load_invalid_json);
  RUN_TEST(test_expand_home);
  RUN_TEST(test_expand_home_no_tilde);
  RUN_TEST(test_component_resolution);
}
