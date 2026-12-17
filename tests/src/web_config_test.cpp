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
#include "web_config.h"
static void test_web_config_defaults() {
  WebConfig cfg;
  assert(cfg.base_url.empty());
  assert(cfg.api_key.empty());
  assert(cfg.model_name.empty());
  assert(cfg.timeout_secs == 120);
  assert(cfg.endpoint_path == "/chat/completions");
  assert(cfg.models_path == "/models");
  printf("  PASS: test_web_config_defaults\n");
}
static void test_web_config_validate_empty() {
  WebConfig cfg;
  std::string err;
  assert(!cfg.validate(err));
  assert(!err.empty());
  printf("  PASS: test_web_config_validate_empty\n");
}
static void test_web_config_validate_missing_model() {
  WebConfig cfg;
  cfg.base_url = "http://localhost:8080/v1";
  std::string err;
  assert(!cfg.validate(err));
  assert(err.find("model_name") != std::string::npos);
  printf("  PASS: test_web_config_validate_missing_model\n");
}
static void test_web_config_validate_ok() {
  WebConfig cfg;
  cfg.base_url = "http://localhost:8080/v1";
  cfg.model_name = "test-model";
  std::string err;
  assert(cfg.validate(err));
  printf("  PASS: test_web_config_validate_ok\n");
}
static void test_web_config_urls() {
  WebConfig cfg;
  cfg.base_url = "http://localhost:8080/v1";
  assert(cfg.completions_url() == "http://localhost:8080/v1/chat/completions");
  assert(cfg.models_url() == "http://localhost:8080/v1/models");
  printf("  PASS: test_web_config_urls\n");
}
static void test_web_config_custom_paths() {
  WebConfig cfg;
  cfg.base_url = "https://api.example.com";
  cfg.endpoint_path = "/v1/chat";
  cfg.models_path = "/v1/models";
  assert(cfg.completions_url() == "https://api.example.com/v1/chat");
  assert(cfg.models_url() == "https://api.example.com/v1/models");
  printf("  PASS: test_web_config_custom_paths\n");
}
static void test_web_config_load_file() {
  // Write a temp config file
  const char *path = "/tmp/hali_web_test_config.json";
  {
    std::ofstream f(path);
    f << "{\n";
    f << "  \"base_url\": \"http://localhost:9999/v1\",\n";
    f << "  \"api_key\": \"test-key-123\",\n";
    f << "  \"model_name\": \"my-model\",\n";
    f << "  \"timeout_secs\": 60\n";
    f << "}\n";
  }
  WebConfig cfg;
  std::string err;
  bool ok = web_config_load(path, cfg, err);
  assert(ok);
  assert(cfg.base_url == "http://localhost:9999/v1");
  assert(cfg.api_key == "test-key-123");
  assert(cfg.model_name == "my-model");
  assert(cfg.timeout_secs == 60);
  assert(cfg.endpoint_path == "/chat/completions"); // default
  std::remove(path);
  printf("  PASS: test_web_config_load_file\n");
}
static void test_web_config_load_missing_file() {
  WebConfig cfg;
  std::string err;
  bool ok = web_config_load("/tmp/nonexistent_hali_config.json", cfg, err);
  assert(!ok);
  assert(!err.empty());
  printf("  PASS: test_web_config_load_missing_file\n");
}
static void test_web_config_load_invalid_json() {
  const char *path = "/tmp/hali_web_test_bad.json";
  {
    std::ofstream f(path);
    f << "not valid json{{{";
  }
  WebConfig cfg;
  std::string err;
  bool ok = web_config_load(path, cfg, err);
  assert(!ok);
  assert(!err.empty());
  std::remove(path);
  printf("  PASS: test_web_config_load_invalid_json\n");
}
static void test_web_config_from_env() {
  setenv("HALI_WEB_BASE_URL", "http://env-host:1234/v1", 1);
  setenv("HALI_WEB_MODEL", "env-model", 1);
  setenv("HALI_WEB_API_KEY", "env-key", 1);
  setenv("HALI_WEB_TIMEOUT", "30", 1);
  WebConfig cfg;
  std::string err;
  bool ok = web_config_from_env(cfg, err);
  assert(ok);
  assert(cfg.base_url == "http://env-host:1234/v1");
  assert(cfg.model_name == "env-model");
  assert(cfg.api_key == "env-key");
  assert(cfg.timeout_secs == 30);
  unsetenv("HALI_WEB_BASE_URL");
  unsetenv("HALI_WEB_MODEL");
  unsetenv("HALI_WEB_API_KEY");
  unsetenv("HALI_WEB_TIMEOUT");
  printf("  PASS: test_web_config_from_env\n");
}
static void test_web_config_from_env_missing() {
  unsetenv("HALI_WEB_BASE_URL");
  unsetenv("HALI_WEB_MODEL");
  WebConfig cfg;
  std::string err;
  bool ok = web_config_from_env(cfg, err);
  assert(!ok);
  assert(err.find("HALI_WEB_BASE_URL") != std::string::npos);
  printf("  PASS: test_web_config_from_env_missing\n");
}
void run_web_config_tests() {
  printf("web_config tests:\n");
  test_web_config_defaults();
  test_web_config_validate_empty();
  test_web_config_validate_missing_model();
  test_web_config_validate_ok();
  test_web_config_urls();
  test_web_config_custom_paths();
  test_web_config_load_file();
  test_web_config_load_missing_file();
  test_web_config_load_invalid_json();
  test_web_config_from_env();
  test_web_config_from_env_missing();
  printf("web_config: all tests passed\n\n");
}