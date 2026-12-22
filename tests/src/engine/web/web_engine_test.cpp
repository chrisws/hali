// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#include <cassert>
#include <cstdio>
#include <fstream>
#include <string>
#include "web_engine.h"
static void test_web_engine_default_state() {
  WebEngine eng;
  assert(eng.last_error()[0] == '\0');
  assert(eng.memory_kv_percent() == 0.0f);
  assert(!eng.is_memory_flush());
  assert(!eng.supports_rag());
  assert(!eng.supports_mtp_tuning());
  assert(!eng.supports_kv_control());
  printf("  PASS: test_web_engine_default_state\n");
}
static void test_web_engine_memory_info() {
  WebEngine eng;
  ModelMemoryInfo info = eng.memory_info();
  assert(info.kv_used == 0);
  assert(info.kv_total == 0);
  assert(info.kv_percent == 0.0f);
  assert(info.vram_used == 0);
  assert(info.vram_total == 0);
  assert(info.vram_percent == 0.0f);
  assert(info.advice.find("remote") != std::string::npos);
  printf("  PASS: test_web_engine_memory_info\n");
}
static void test_web_engine_config_setters() {
  WebEngine eng;
  eng.set_temperature(0.5f);
  eng.set_top_p(0.9f);
  eng.set_top_k(20);
  eng.set_max_tokens(512);
  eng.set_min_p(0.01f);
  eng.set_seed(42);
  eng.set_log_level(2);
  eng.add_stop("\n");
  eng.add_stop("END");
  // No crash = pass
  printf("  PASS: test_web_engine_config_setters\n");
}
static void test_web_engine_load_model_missing_config() {
  WebEngine eng;
  ModelLoad load;
  load.model_path = "/tmp/nonexistent_web_config.json";
  bool ok = eng.load_model(load);
  assert(!ok);
  assert(std::string(eng.last_error()).find("config") != std::string::npos);
  printf("  PASS: test_web_engine_load_model_missing_config\n");
}
static void test_web_engine_load_model_valid_config() {
  const char *path = "/tmp/hali_web_engine_test_config.json";
  {
    std::ofstream f(path);
    f << "{\n";
    f << "  \"base_url\": \"http://localhost:19999/v1\",\n";
    f << "  \"model_name\": \"test-model\"\n";
    f << "}\n";
  }
  WebEngine eng;
  ModelLoad load;
  load.model_path = path;
  bool ok = eng.load_model(load);
  assert(ok);
  assert(eng.last_error()[0] == '\0');
  std::remove(path);
  printf("  PASS: test_web_engine_load_model_valid_config\n");
}
static void test_web_engine_reset() {
  WebEngine eng;
  ModelLoad load;
  load.model_path = "";
  // Set env for config
  setenv("HALI_WEB_BASE_URL", "http://localhost:19999/v1", 1);
  setenv("HALI_WEB_MODEL", "test-model", 1);
  bool ok = eng.load_model(load);
  assert(ok);
  eng.reset();
  assert(eng.last_error()[0] == '\0');
  unsetenv("HALI_WEB_BASE_URL");
  unsetenv("HALI_WEB_MODEL");
  printf("  PASS: test_web_engine_reset\n");
}
static void test_web_engine_add_message_no_config() {
  WebEngine eng;
  ModelIter iter;
  // Without loading a config, add_message should fail gracefully
  bool ok = eng.add_message(iter, "user", "hello");
  // It will try to send a request and fail, but shouldn't crash
  (void)ok;
  printf("  PASS: test_web_engine_add_message_no_config\n");
}
static void test_web_engine_next_empty() {
  WebEngine eng;
  ModelIter iter;
  // No active generation - next should return empty
  std::string result = eng.next(iter);
  assert(result.empty());
  printf("  PASS: test_web_engine_next_empty\n");
}
static void test_web_engine_injected_config() {
  WebConfig cfg;
  cfg.base_url = "http://localhost:19999/v1";
  cfg.model_name = "injected-model";
  WebEngine eng;
  eng.set_config(cfg);
  ModelLoad load;   // empty model_path - must not fall back to env
  bool ok = eng.load_model(load);
  assert(ok);
  assert(eng.last_error()[0] == '\0');
  printf("  PASS: test_web_engine_injected_config\n");
}
static void test_web_engine_injected_config_invalid() {
  WebConfig cfg;   // nothing set
  WebEngine eng;
  eng.set_config(cfg);
  ModelLoad load;
  bool ok = eng.load_model(load);
  assert(!ok);
  assert(std::string(eng.last_error()).find("invalid") != std::string::npos);
  printf("  PASS: test_web_engine_injected_config_invalid\n");
}
void run_web_engine_tests() {
  printf("web_engine tests:\n");
  test_web_engine_default_state();
  test_web_engine_memory_info();
  test_web_engine_config_setters();
  test_web_engine_load_model_missing_config();
  test_web_engine_load_model_valid_config();
  test_web_engine_reset();
  test_web_engine_add_message_no_config();
  test_web_engine_next_empty();
  test_web_engine_injected_config();
  test_web_engine_injected_config_invalid();
  printf("web_engine: all tests passed\n\n");
}