// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include "web_config.h"
#include "util/json.h"
#include <cstdlib>
#include <fstream>
#include <sstream>

bool web_config_load(const std::string &json_path,
                     WebConfig &out,
                     std::string &err) {
  std::ifstream file(json_path);
  if (!file.is_open()) {
    err = "cannot open config file: " + json_path;
    return false;
  }
  std::stringstream buffer;
  buffer << file.rdbuf();
  std::string content = buffer.str();
  file.close();
  json::JsonDoc doc = json::parse(content);
  if (!doc.is_valid()) {
    err = "invalid JSON in config file: " + json_path;
    return false;
  }
  json::JsonValue root = doc.get_root();
  if (!root.is_object()) {
    err = "config root is not a JSON object";
    return false;
  }
  std::string val;
  int ival;
  if (root.get_str("base_url", val)) {
    out.base_url = val;
  }
  if (root.get_str("api_key", val)) {
    out.api_key = val;
  }
  if (root.get_str("model_name", val)) {
    out.model_name = val;
  }
  if (root.get_int("timeout_secs", ival)) {
    out.timeout_secs = ival;
  }
  if (root.get_str("endpoint_path", val)) {
    out.endpoint_path = val;
  }
  if (root.get_str("models_path", val)) {
    out.models_path = val;
  }
  return out.validate(err);
}

bool web_config_from_env(WebConfig &out, std::string &err) {
  const char *base_url = std::getenv("HALI_WEB_BASE_URL");
  const char *api_key  = std::getenv("HALI_WEB_API_KEY");
  const char *model    = std::getenv("HALI_WEB_MODEL");
  const char *timeout  = std::getenv("HALI_WEB_TIMEOUT");
  if (!base_url || std::string(base_url).empty()) {
    err = "HALI_WEB_BASE_URL is not set";
    return false;
  }
  if (!model || std::string(model).empty()) {
    err = "HALI_WEB_MODEL is not set";
    return false;
  }
  out.base_url = base_url;
  out.model_name = model;
  if (api_key) {
    out.api_key = api_key;
  }
  if (timeout) {
    out.timeout_secs = std::atoi(timeout);
  }
  return out.validate(err);
}
