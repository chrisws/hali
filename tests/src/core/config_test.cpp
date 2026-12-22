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

#include "config.h"
#include "json.h"

using namespace std;

static void test_set_value_float() {
  HaliConfig cfg;
  bool reparam = false;
  string msg;

  int rc = cfg.set_value("temperature", "0.5", reparam, msg);
  assert(rc == 0);
  assert(cfg.temperature_ == 0.5f);
  assert(reparam == true);

  rc = cfg.set_value("top_p", "0.9", reparam, msg);
  assert(rc == 0);
  assert(cfg.top_p_ == 0.9f);
  assert(reparam == true);

  rc = cfg.set_value("min_p", "0.1", reparam, msg);
  assert(rc == 0);
  assert(cfg.min_p_ == 0.1f);
  assert(reparam == true);

  cout << "test_set_value_float passed" << endl;
}

static void test_set_value_int() {
  HaliConfig cfg;
  bool reparam = false;
  string msg;

  int rc = cfg.set_value("top_k", "40", reparam, msg);
  assert(rc == 0);
  assert(cfg.top_k_ == 40);
  assert(reparam == true);

  rc = cfg.set_value("penalty_last_n", "512", reparam, msg);
  assert(rc == 0);
  assert(cfg.penalty_last_n_ == 512);
  assert(reparam == true);

  rc = cfg.set_value("rag_top_k", "10", reparam, msg);
  assert(rc == 0);
  assert(cfg.rag_top_k_ == 10);
  assert(reparam == false);

  cout << "test_set_value_int passed" << endl;
}

static void test_set_value_bool() {
  HaliConfig cfg;
  bool reparam = false;
  string msg;

  int rc = cfg.set_value("offload_kqv", "true", reparam, msg);
  assert(rc == 0);
  assert(cfg.offload_kqv_ == true);

  rc = cfg.set_value("offload_kqv", "false", reparam, msg);
  assert(rc == 0);
  assert(cfg.offload_kqv_ == false);

  cout << "test_set_value_bool passed" << endl;
}

static void test_rag_enabled_default() {
  HaliConfig cfg;
  assert(cfg.rag_enabled_ == true);
  cout << "test_rag_enabled_default passed" << endl;
}

static void test_rag_enabled_set_value() {
  HaliConfig cfg;
  bool reparam = false;
  string msg;

  int rc = cfg.set_value("rag_enabled", "false", reparam, msg);
  assert(rc == 0);
  assert(cfg.rag_enabled_ == false);

  rc = cfg.set_value("rag_enabled", "true", reparam, msg);
  assert(rc == 0);
  assert(cfg.rag_enabled_ == true);

  cout << "test_rag_enabled_set_value passed" << endl;
}

static void test_rag_enabled_load() {
  const string sandbox = "/tmp/hali_test_rag_enabled";
  const string path = sandbox + "/.hali/settings.json";
  const string content =
    "{\n"
    "  \"rag\": { \"embed_path\": \"/tmp/bert.gguf\", \"top_k\": 5, \"enabled\": false }\n"
    "}\n";
  {
    std::filesystem::create_directories(sandbox + "/.hali");
    ofstream f(path);
    f << content;
  }

  HaliConfig cfg;
  cfg.sandbox_ = sandbox;
  cfg.load_settings();

  assert(cfg.rag_enabled_ == false);
  assert(cfg.embed_path_ == "/tmp/bert.gguf");
  assert(cfg.rag_top_k_ == 5);

  // Verify introspect round-trips the value
  string json = cfg.introspect();
  auto doc = json::parse(json);
  assert(doc.is_valid());
  auto root = doc.get_root();
  auto rag = root.get_child("rag");
  bool enabled = true;
  assert(rag.get_bool("enabled", enabled));
  assert(enabled == false);

  std::error_code ec;
  std::filesystem::remove_all(sandbox, ec);

  cout << "test_rag_enabled_load passed" << endl;
}

static void test_set_value_unknown_key() {
  HaliConfig cfg;
  bool reparam = false;
  string msg;

  int rc = cfg.set_value("nonexistent", "1", reparam, msg);
  assert(rc == 1);

  cout << "test_set_value_unknown_key passed" << endl;
}

static void test_set_value_parse_error() {
  HaliConfig cfg;
  bool reparam = false;
  string msg;

  int rc = cfg.set_value("temperature", "not_a_number", reparam, msg);
  assert(rc == 2);
  assert(!msg.empty());

  cout << "test_set_value_parse_error passed" << endl;
}

static void test_set_value_run_allowed() {
  HaliConfig cfg;
  bool reparam = false;
  string msg;

  int rc = cfg.set_value("run_allowed", "ls,cat,grep", reparam, msg);
  assert(rc == 0);
  assert(cfg.run_allowed_.size() == 3);
  assert(cfg.run_allowed_[0] == "ls");
  assert(cfg.run_allowed_[1] == "cat");
  assert(cfg.run_allowed_[2] == "grep");

  rc = cfg.set_value("run_allowed", "none", reparam, msg);
  assert(rc == 0);
  assert(cfg.run_allowed_.empty());

  cout << "test_set_value_run_allowed passed" << endl;
}

static void test_set_value_gpu_layers() {
  HaliConfig cfg;
  bool reparam = false;
  string msg;

  int rc = cfg.set_value("n_gpu_layers", "48", reparam, msg);
  assert(rc == 0);
  assert(cfg.n_gpu_layers_ == 48);
  assert(msg.find("next /model load") != string::npos);

  cout << "test_set_value_gpu_layers passed" << endl;
}

static void test_introspect_nested() {
  HaliConfig cfg;
  cfg.model_path_ = "/tmp/test.gguf";
  cfg.rag_top_k_ = 8;
  cfg.mtp_enabled_ = true;
  cfg.mtp_n_max_ = 5;
  cfg.mcp_host_ = "10.0.0.1";
  cfg.mcp_port_ = 9999;
  cfg.log_level_str_ = "2";

  string json = cfg.introspect();

  // Verify nested structure
  assert(json.find("\"model\"") != string::npos);
  assert(json.find("\"rag\"") != string::npos);
  assert(json.find("\"mtp\"") != string::npos);
  assert(json.find("\"suffix\"") != string::npos);
  assert(json.find("\"audio\"") != string::npos);
  assert(json.find("\"mcp\"") != string::npos);
  assert(json.find("\"logging\"") != string::npos);

  // Verify values are present
  assert(json.find("/tmp/test.gguf") != string::npos);
  assert(json.find("10.0.0.1") != string::npos);
  assert(json.find("9999") != string::npos);

  // Verify it's valid JSON
  auto doc = json::parse(json);
  assert(doc.is_valid());
  auto root = doc.get_root();
  assert(root.is_object());

  auto model = root.get_child("model");
  assert(model.is_object());
  string path;
  assert(model.get_str("path", path));
  assert(path == "/tmp/test.gguf");

  auto rag = root.get_child("rag");
  assert(rag.is_object());
  int rag_k = 0;
  assert(rag.get_int("top_k", rag_k));
  assert(rag_k == 8);
  string embed;
  assert(rag.get_str("embed_path", embed));
  assert(embed == "");

  auto mcp = root.get_child("mcp");
  assert(mcp.is_object());
  string host;
  int port = 0;
  assert(mcp.get_str("host", host));
  assert(mcp.get_int("port", port));
  assert(host == "10.0.0.1");
  assert(port == 9999);

  cout << "test_introspect_nested passed" << endl;
}

static void test_load_settings_nested() {
  // Write a temp config file
  const string sandbox = "/tmp/hali_test_config";
  const string path = sandbox + "/.hali/settings.json";
  const string content =
    "{\n"
    "  \"model\": { \"path\": \"/tmp/a.gguf\", \"n_ctx\": 1234, \"temperature\": 0.7 },\n"
    "  \"rag\": { \"embed_path\": \"/tmp/bert.gguf\", \"top_k\": 12 },\n"
    "  \"mtp\": { \"enabled\": false, \"n_max\": 7 },\n"
    "  \"mcp\": { \"host\": \"192.168.1.1\", \"port\": 8080 },\n"
    "  \"logging\": { \"level\": \"3\", \"file\": \"/tmp/test.log\" }\n"
    "}\n";
  {
    std::filesystem::create_directories(sandbox + "/.hali");
    ofstream f(path);
    f << content;
  }

  HaliConfig cfg;
  cfg.sandbox_ = sandbox;
  cfg.load_settings();

  assert(cfg.model_path_ == "/tmp/a.gguf");
  assert(cfg.n_ctx_ == 1234);
  assert(cfg.temperature_ == 0.7f);
  assert(cfg.rag_top_k_ == 12);
  assert(cfg.embed_path_ == "/tmp/bert.gguf");
  assert(cfg.mtp_enabled_ == false);
  assert(cfg.mtp_n_max_ == 7);
  assert(cfg.mcp_host_ == "192.168.1.1");
  assert(cfg.mcp_port_ == 8080);
  assert(cfg.log_level_str_ == "3");
  assert(cfg.log_file_ == "/tmp/test.log");

  // Cleanup
  std::error_code ec;
  std::filesystem::remove_all(sandbox, ec);

  cout << "test_load_settings_nested passed" << endl;
}

static void test_introspect_float_precision() {
  HaliConfig cfg;
  cfg.temperature_ = 0.2f;
  cfg.top_p_ = 0.95f;
  cfg.min_p_ = 0.0f;
  cfg.penalty_repeat_ = 1.0f;

  string json = cfg.introspect();

  // Must not contain full-precision float artifacts
  assert(json.find("0.20000000298023224") == string::npos);
  assert(json.find("0.94999998807907104") == string::npos);

  // Verify round-trip: parse back and check values
  auto doc = json::parse(json);
  assert(doc.is_valid());
  auto root = doc.get_root();
  auto model = root.get_child("model");
  float temp = 0;
  assert(model.get_float("temperature", temp));
  assert(temp == 0.2f);
  float top_p = 0;
  assert(model.get_float("top_p", top_p));
  assert(top_p == 0.95f);
  float min_p = 1.0f;
  assert(model.get_float("min_p", min_p));
  assert(min_p == 0.0f);

  cout << "test_introspect_float_precision passed" << endl;
}

static void test_log_erase_default() {
  HaliConfig cfg;
  assert(cfg.log_erase_ == false);
  cout << "test_log_erase_default passed" << endl;
}

static void test_log_erase_load() {
  const string sandbox = "/tmp/hali_test_erase";
  const string path = sandbox + "/.hali/settings.json";
  const string content =
    "{\n"
    "  \"logging\": { \"level\": \"1\", \"file\": \"/tmp/erase_test.log\", \"erase\": true }\n"
    "}\n";
  {
    std::filesystem::create_directories(sandbox + "/.hali");
    ofstream f(path);
    f << content;
  }

  HaliConfig cfg;
  cfg.sandbox_ = sandbox;
  cfg.load_settings();

  assert(cfg.log_erase_ == true);
  assert(cfg.log_file_ == "/tmp/erase_test.log");

  // Verify introspect round-trips the value
  string json = cfg.introspect();
  auto doc = json::parse(json);
  assert(doc.is_valid());
  auto root = doc.get_root();
  auto logging = root.get_child("logging");
  bool erase = false;
  assert(logging.get_bool("erase", erase));
  assert(erase == true);

  // Cleanup
  std::error_code ec;
  std::filesystem::remove_all(sandbox, ec);

  cout << "test_log_erase_load passed" << endl;
}

static void test_controls_defaults() {
  HaliConfig cfg;
  assert(cfg.disable_write_validate_ == false);
  assert(cfg.disable_patch_validate_ == false);
  assert(cfg.disable_overwrite_validate_ == false);
  assert(cfg.permission_prompt_ == false);
  assert(cfg.disable_run_ == false);
  assert(cfg.disable_curl_ == false);
  assert(cfg.disable_move_ == false);
  assert(cfg.disable_save_on_exit_ == false);
  assert(cfg.val_write_size_warn_ == 1000);
  cout << "test_controls_defaults passed" << endl;
}

static void test_controls_load() {
  const string sandbox = "/tmp/hali_test_controls";
  const string path = sandbox + "/.hali/settings.json";
  const string content =
    "{\n"
    "  \"controls\": {\n"
    "    \"disable_write_validate\": true,\n"
    "    \"disable_patch_validate\": false,\n"
    "    \"disable_overwrite_validate\": true,\n"
    "    \"permission_prompt\": true,\n"
    "    \"disable_curl\": true,\n"
    "    \"val_write_size_warn\": 8000\n"
    "  }\n"
    "}\n";
  {
    std::filesystem::create_directories(sandbox + "/.hali");
    ofstream f(path);
    f << content;
  }

  HaliConfig cfg;
  cfg.sandbox_ = sandbox;
  cfg.load_settings();

  assert(cfg.disable_write_validate_ == true);
  assert(cfg.disable_patch_validate_ == false);
  assert(cfg.disable_overwrite_validate_ == true);
  assert(cfg.permission_prompt_ == true);
  assert(cfg.disable_curl_ == true);
  assert(cfg.val_write_size_warn_ == 8000);

  string json = cfg.introspect();
  auto doc = json::parse(json);
  assert(doc.is_valid());
  auto root = doc.get_root();
  auto controls = root.get_child("controls");
  bool v1 = false, v2 = false, v3 = false, pp = false, dc = false;
  int wsw = 0;
  assert(controls.get_bool("disable_write_validate", v1));
  assert(controls.get_bool("disable_patch_validate", v2));
  assert(controls.get_bool("disable_overwrite_validate", v3));
  assert(controls.get_bool("permission_prompt", pp));
  assert(controls.get_bool("disable_curl", dc));
  assert(controls.get_int("val_write_size_warn", wsw));
  assert(v1 == true);
  assert(v2 == false);
  assert(v3 == true);
  assert(pp == true);
  assert(dc == true);
  assert(wsw == 8000);

  std::error_code ec;
  std::filesystem::remove_all(sandbox, ec);

  cout << "test_controls_load passed" << endl;
}

static void test_system_prompt_extra_dirs() {
  HaliConfig cfg;
  cfg.sandbox_ = "/tmp/sandbox";

  // Without extra dirs - should not mention them
  string prompt = cfg.build_system_prompt();
  assert(prompt.find("extra directories") == string::npos);

  // With extra dirs - should list them
  cfg.extra_dirs_.push_back("/opt/shared");
  cfg.extra_dirs_.push_back("/usr/include");

  prompt = cfg.build_system_prompt();
  assert(prompt.find("extra directories") != string::npos);
  assert(prompt.find("/opt/shared") != string::npos);
  assert(prompt.find("/usr/include") != string::npos);

  cout << "test_system_prompt_extra_dirs passed" << endl;
}

static void test_disable_curl_prompt() {
  HaliConfig cfg;
  cfg.sandbox_ = "/tmp/sandbox";

  // Default: TOOL:CURL should be present
  string prompt = cfg.build_system_prompt();
  assert(prompt.find("TOOL:CURL") != string::npos);

  // Disabled: TOOL:CURL should NOT be present
  cfg.disable_curl_ = true;
  prompt = cfg.build_system_prompt();
  assert(prompt.find("TOOL:CURL") == string::npos);

  cout << "test_disable_curl_prompt passed" << endl;
}

static void test_disable_move_prompt() {
  HaliConfig cfg;
  cfg.sandbox_ = "/tmp/sandbox";

  // Default (false): TOOL:MOVE should be present
  string prompt = cfg.build_system_prompt();
  assert(prompt.find("TOOL:MOVE") != string::npos);

  // Disabled: TOOL:MOVE should NOT be present
  cfg.disable_move_ = true;
  prompt = cfg.build_system_prompt();
  assert(prompt.find("TOOL:MOVE") == string::npos);

  // Re-enabled: TOOL:MOVE should be present
  cfg.disable_move_ = false;
  prompt = cfg.build_system_prompt();
  assert(prompt.find("TOOL:MOVE") != string::npos);

  cout << "test_disable_move_prompt passed" << endl;
}

static void test_introspect_knowledge_files_filter() {
  HaliConfig cfg;

  // Simulate what main.cpp does: auto-included + user files
  cfg.knowledge_files_.push_back("AGENTS.md");
  cfg.knowledge_files_.push_back("hali.md");
  cfg.knowledge_files_.push_back("persona.md");
  cfg.knowledge_files_.push_back("my_notes.md");
  cfg.knowledge_files_.push_back("project_guide.md");

  string json = cfg.introspect();

  // Auto-included files must NOT appear in the serialized config
  assert(json.find("AGENTS.md") == string::npos);
  assert(json.find("hali.md") == string::npos);
  assert(json.find("persona.md") == string::npos);

  // User-specified files MUST appear
  assert(json.find("my_notes.md") != string::npos);
  assert(json.find("project_guide.md") != string::npos);

  // Verify the array has exactly 2 entries
  auto doc = json::parse(json);
  assert(doc.is_valid());
  auto root = doc.get_root();
  vector<json::JsonValue> kfs;
  assert(root.get_array("knowledge_files", kfs));
  assert(kfs.size() == 2);

  cout << "test_introspect_knowledge_files_filter passed" << endl;
}

static void test_tools_adb_set_value() {
  HaliConfig cfg;
  bool reparam = false;
  string msg;

  // Default should be empty
  assert(cfg.adb_path_.empty());

  int rc = cfg.set_value("tools.adb", "/usr/local/bin/adb", reparam, msg);
  assert(rc == 0);
  assert(cfg.adb_path_ == "/usr/local/bin/adb");

  // Can be cleared
  rc = cfg.set_value("tools.adb", "", reparam, msg);
  assert(rc == 0);
  assert(cfg.adb_path_.empty());

  cout << "test_tools_adb_set_value passed" << endl;
}

static void test_tools_adb_introspect() {
  HaliConfig cfg;
  cfg.adb_path_ = "/opt/android/platform-tools/adb";

  string json_str = cfg.introspect();
  auto doc = json::parse(json_str);
  assert(doc.is_valid());

  auto root = doc.get_root();
  auto tools = root.get_child("tools");
  assert(tools.is_object());

  string adb;
  tools.get_str("adb", adb);
  assert(adb == "/opt/android/platform-tools/adb");

  cout << "test_tools_adb_introspect passed" << endl;
}

static void test_tools_adb_load() {
  // Write a settings file with tools.adb
  namespace fs = std::filesystem;
  string sandbox = "/tmp/hali_test_tools_adb";
  fs::create_directories(sandbox + "/.hali");
  string path = sandbox + "/.hali/settings.json";

  {
    ofstream f(path);
    f << "{\n"
      << "  \"tools\": {\n"
      << "    \"adb\": \"/usr/bin/adb\"\n"
      << "  }\n"
      << "}\n";
  }

  HaliConfig cfg;
  cfg.sandbox_ = sandbox;
  cfg.load_settings();
  assert(cfg.adb_path_ == "/usr/bin/adb");

  // Cleanup
  fs::remove_all(sandbox);

  cout << "test_tools_adb_load passed" << endl;
}

static void test_session_key() {
  HaliConfig cfg;
  // Key should be exactly 8 hex characters
  assert(cfg.session_key_.size() == 8);
  for (char c : cfg.session_key_) {
    assert((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
  }

  // Two instances should (almost certainly) have different keys
  HaliConfig cfg2;
  assert(cfg.session_key_ != cfg2.session_key_);

  // Key should appear in the system prompt
  string prompt = cfg.build_system_prompt();
  assert(prompt.find(cfg.session_key_) != string::npos);

  cout << "test_session_key passed" << endl;
}

static void test_remote_defaults() {
  HaliConfig cfg;
  assert(cfg.remote_enabled_ == false);
  assert(cfg.remote_base_url_.empty());
  assert(cfg.remote_model_.empty());
  assert(cfg.remote_timeout_secs_ == 120);
  assert(cfg.remote_endpoint_path_ == "/chat/completions");
  assert(cfg.remote_models_path_ == "/models");
  // An unconfigured remote config must not validate.
  WebConfig wcfg = cfg.remote_config();
  string err;
  assert(!wcfg.validate(err));
  cout << "test_remote_defaults passed" << endl;
}
static void test_remote_load() {
  const string sandbox = "/tmp/hali_test_remote";
  const string path = sandbox + "/.hali/settings.json";
  const string content =
    "{\n"
    "  \"web\": { \"enabled\": true, \"port\": 9090 },\n"
    "  \"remote\": {\n"
    "    \"enabled\": true,\n"
    "    \"base_url\": \"http://localhost:11434/v1\",\n"
    "    \"api_key\": \"secret\",\n"
    "    \"model\": \"remote-model\",\n"
    "    \"timeout_secs\": 45,\n"
    "    \"endpoint_path\": \"/chat/completions\",\n"
    "    \"models_path\": \"/models\"\n"
    "  }\n"
    "}\n";
  {
    std::filesystem::create_directories(sandbox + "/.hali");
    ofstream f(path);
    f << content;
  }
  HaliConfig cfg;
  cfg.sandbox_ = sandbox;
  cfg.load_settings();
  assert(cfg.remote_enabled_ == true);
  assert(cfg.remote_base_url_ == "http://localhost:11434/v1");
  assert(cfg.remote_api_key_ == "secret");
  assert(cfg.remote_model_ == "remote-model");
  assert(cfg.remote_timeout_secs_ == 45);
  // The GUI web section must stay independent of the remote section.
  assert(cfg.web_enabled_ == true);
  assert(cfg.web_port_ == 9090);
  WebConfig wcfg = cfg.remote_config();
  string err;
  assert(wcfg.validate(err));
  assert(wcfg.base_url == "http://localhost:11434/v1");
  assert(wcfg.api_key == "secret");
  assert(wcfg.model_name == "remote-model");
  assert(wcfg.timeout_secs == 45);
  assert(wcfg.completions_url() == "http://localhost:11434/v1/chat/completions");
  std::error_code ec;
  std::filesystem::remove_all(sandbox, ec);
  cout << "test_remote_load passed" << endl;
}
static void test_remote_custom_paths() {
  HaliConfig cfg;
  cfg.remote_base_url_ = "https://api.example.com";
  cfg.remote_model_ = "m";
  cfg.remote_endpoint_path_ = "/v1/chat";
  cfg.remote_models_path_ = "/v1/models";
  WebConfig wcfg = cfg.remote_config();
  assert(wcfg.completions_url() == "https://api.example.com/v1/chat");
  assert(wcfg.models_url() == "https://api.example.com/v1/models");
  cout << "test_remote_custom_paths passed" << endl;
}
// Exercises the exit path: save_settings() writes introspect(), and a fresh
// config must read the remote section back verbatim.
static void test_remote_save_roundtrip() {
  const string sandbox = "/tmp/hali_test_remote_save";
  HaliConfig cfg;
  cfg.sandbox_ = sandbox;
  cfg.remote_enabled_ = true;
  cfg.remote_base_url_ = "http://localhost:11434/v1";
  cfg.remote_api_key_ = "secret";
  cfg.remote_model_ = "remote-model";
  cfg.remote_timeout_secs_ = 45;
  cfg.remote_endpoint_path_ = "/v1/chat";
  cfg.remote_models_path_ = "/v1/models";
  assert(cfg.save_settings());
  HaliConfig reloaded;
  reloaded.sandbox_ = sandbox;
  reloaded.load_settings();
  assert(reloaded.remote_enabled_ == true);
  assert(reloaded.remote_base_url_ == "http://localhost:11434/v1");
  assert(reloaded.remote_api_key_ == "secret");
  assert(reloaded.remote_model_ == "remote-model");
  assert(reloaded.remote_timeout_secs_ == 45);
  assert(reloaded.remote_endpoint_path_ == "/v1/chat");
  assert(reloaded.remote_models_path_ == "/v1/models");
  WebConfig wcfg = reloaded.remote_config();
  string err;
  assert(wcfg.validate(err));
  assert(wcfg.completions_url() == "http://localhost:11434/v1/v1/chat");
  std::error_code ec;
  std::filesystem::remove_all(sandbox, ec);
  cout << "test_remote_save_roundtrip passed" << endl;
}
static void test_model_shards() {
  // Test that model_shards_ is saved and loaded correctly
  HaliConfig cfg;
  cfg.model_path_ = "/tmp/model-00001-of-00002.gguf";
  cfg.model_shards_ = {"/tmp/model-00002-of-00002.gguf"};

  // Save to a temp file
  std::string path = ".hali/test_shards.json";
  std::error_code ec;
  std::filesystem::create_directories(".hali", ec);
  cfg.set_config(path);
  cfg.save_settings();

  // Load back
  HaliConfig cfg2;
  cfg2.set_config(path);
  cfg2.load_settings();

  assert(cfg2.model_path_ == "/tmp/model-00001-of-00002.gguf");
  assert(cfg2.model_shards_.size() == 1);
  assert(cfg2.model_shards_[0] == "/tmp/model-00002-of-00002.gguf");

  // Test empty shards (no shards key in config)
  HaliConfig cfg3;
  cfg3.model_path_ = "/tmp/single.gguf";
  cfg3.set_config(path);
  cfg3.save_settings();

  HaliConfig cfg4;
  cfg4.set_config(path);
  cfg4.load_settings();
  assert(cfg4.model_shards_.empty());

  std::filesystem::remove(path, ec);
  cout << "test_model_shards passed" << endl;
}

void config_test() {
  cout << "=== Config Tests (plan 12) ===\n\n";
  test_session_key();
  test_set_value_float();
  test_set_value_int();
  test_set_value_bool();
  test_rag_enabled_default();
  test_rag_enabled_set_value();
  test_rag_enabled_load();
  test_set_value_unknown_key();
  test_set_value_parse_error();
  test_set_value_run_allowed();
  test_set_value_gpu_layers();
  test_introspect_nested();
  test_load_settings_nested();
  test_introspect_float_precision();
  test_log_erase_default();
  test_log_erase_load();
  test_controls_defaults();
  test_controls_load();
  test_disable_curl_prompt();
  test_disable_move_prompt();
  test_system_prompt_extra_dirs();
  test_introspect_knowledge_files_filter();
  test_tools_adb_set_value();
  test_tools_adb_introspect();
  test_tools_adb_load();
  test_remote_defaults();
  test_remote_load();
  test_remote_custom_paths();
  test_remote_save_roundtrip();
  test_model_shards();
  cout << "\nAll config tests passed!\n" << endl;
}