// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#include "basalt_config.h"

#include "util/json.h"

#include <cstdlib>
#include <fstream>
#include <sstream>

const char *const kBasaltPretoks[] = {"qwen35", "glm4", "joyai"};
const int kBasaltPretokCount = 3;

namespace {

// True when `value` names a known pretokenizer dialect.
bool is_known_pretok(const std::string &value) {
  for (int i = 0; i < kBasaltPretokCount; i++) {
    if (value == kBasaltPretoks[i]) {
      return true;
    }
  }
  return false;
}

// Read a whole file into a string. Returns false if it cannot be opened.
bool read_whole_file(const std::string &path, std::string &out) {
  std::ifstream file(path);
  if (!file.is_open()) {
    return false;
  }
  std::stringstream buffer;
  buffer << file.rdbuf();
  out = buffer.str();
  return true;
}

} // namespace

// ---------------------------------------------------------------------------
// Free helpers
// ---------------------------------------------------------------------------
std::vector<std::string> basalt_split_args(const std::string &cmd) {
  std::vector<std::string> args;
  std::string token;
  bool in_single = false;
  bool in_double = false;
  bool has_token = false;
  for (char c : cmd) {
    if (c == '\'' && !in_double) {
      in_single = !in_single;
      has_token = true;
    } else if (c == '"' && !in_single) {
      in_double = !in_double;
      has_token = true;
    } else if ((c == ' ' || c == '\t') && !in_single && !in_double) {
      if (has_token) {
        args.push_back(token);
        token.clear();
        has_token = false;
      }
    } else {
      token += c;
      has_token = true;
    }
  }
  if (has_token) {
    args.push_back(token);
  }
  return args;
}

std::string basalt_expand_home(const std::string &path) {
  if (path.empty() || path[0] != '~') {
    return path;
  }
  const char *home = std::getenv("HOME");
  if (!home) {
    return path;
  }
  if (path.size() > 1 && path[1] != '/') {
    return path;
  }
  return std::string(home) + path.substr(1);
}

// ---------------------------------------------------------------------------
// BasaltConfig
// ---------------------------------------------------------------------------
std::vector<std::string> BasaltConfig::argv() const {
  if (exe_path.empty()) {
    return {};
  }
  std::vector<std::string> out;
  out.push_back(exe_path);
  if (!arg_list.empty()) {
    for (const auto &a : arg_list) {
      out.push_back(a);
    }
    return out;
  }
  for (const auto &a : basalt_split_args(args)) {
    out.push_back(a);
  }
  return out;
}

bool BasaltConfig::validate(std::string &err) const {
  if (exe_path.empty()) {
    err = "exe_path is empty";
    return false;
  }
  if (!pretok.empty() && !is_known_pretok(pretok)) {
    err = "pretok must be one of: qwen35, glm4, joyai";
    return false;
  }
  return true;
}

// ---------------------------------------------------------------------------
// Loaders
// ---------------------------------------------------------------------------
bool basalt_config_load(const std::string &json_path, BasaltConfig &out,
                        std::string &err) {
  std::string content;
  if (!read_whole_file(json_path, content)) {
    err = "cannot open config file: " + json_path;
    return false;
  }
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
  out.config_path = json_path;
  std::string val;
  int ival = 0;
  if (root.get_str("exe_path", val)) {
    out.exe_path = basalt_expand_home(val);
  }
  if (root.get_str("model_pack", val)) {
    out.model_pack = basalt_expand_home(val);
  }
  if (root.get_str("model_name", val)) {
    out.model_name = val;
  }
  if (root.get_str("arch", val)) {
    out.arch = val;
  }
  if (root.get_str("cwd", val)) {
    out.cwd = basalt_expand_home(val);
  }
  if (root.get_str("pretok", val)) {
    out.pretok = val;
  }
  if (root.get_int("log_level", ival)) {
    out.log_level = ival;
  }
  if (root.get_str("args", val)) {
    out.args = val;
  } else {
    std::vector<json::JsonValue> items;
    if (root.get_array("args", items)) {
      out.arg_list.clear();
      for (const auto &item : items) {
        out.arg_list.push_back(item.get_str());
      }
    }
  }
  return out.validate(err);
}

bool basalt_config_from_env(BasaltConfig &out, std::string &err) {
  const char *exe = std::getenv("HALI_BASALT_EXE");
  if (!exe || std::string(exe).empty()) {
    err = "HALI_BASALT_EXE is not set";
    return false;
  }
  out.exe_path = exe;
  const char *pack = std::getenv("HALI_BASALT_PACK");
  if (pack) {
    out.model_pack = pack;
  }
  const char *model = std::getenv("HALI_BASALT_MODEL");
  if (model) {
    out.model_name = model;
  }
  const char *arch = std::getenv("HALI_BASALT_ARCH");
  if (arch) {
    out.arch = arch;
  }
  const char *args = std::getenv("HALI_BASALT_ARGS");
  if (args) {
    out.args = args;
  }
  const char *cwd = std::getenv("HALI_BASALT_CWD");
  if (cwd) {
    out.cwd = cwd;
  }
  const char *pretok = std::getenv("HALI_BASALT_PRETOK");
  if (pretok) {
    out.pretok = pretok;
  }
  const char *log = std::getenv("HALI_BASALT_LOG");
  if (log) {
    out.log_level = std::atoi(log);
  }
  return out.validate(err);
}