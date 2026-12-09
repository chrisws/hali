// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#include "strata_config.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include "json.h"
namespace fs = std::filesystem;
// ---------------------------------------------------------------------------
// strata_expand_home
// ---------------------------------------------------------------------------
std::string strata_expand_home(const std::string &path) {
  if (path.size() >= 2 && path.substr(0, 2) == "~/") {
    const char *home = getenv("HOME");
    if (home) {
      return std::string(home) + "/" + path.substr(2);
    }
  }
  return path;
}
// ---------------------------------------------------------------------------
// strata_resolve_component
// ---------------------------------------------------------------------------
std::string strata_resolve_component(const std::string &reference) {
  // Expected format: component:<name>/<prog>
  // e.g. component:strata-q4-lite/strata-q4-lite
  const std::string prefix = "component:";
  if (reference.substr(0, prefix.size()) != prefix) {
    // Not a component reference — return as-is (after ~ expansion)
    return strata_expand_home(reference);
  }
  std::string body = reference.substr(prefix.size());
  // Split into name and prog
  size_t slash = body.find('/');
  if (slash == std::string::npos) {
    return "";
  }
  std::string name = body.substr(0, slash);
  std::string prog = body.substr(slash + 1);
  // Base directory: ~/.local/share/strata/components
  const char *home = getenv("HOME");
  if (!home) {
    return "";
  }
  fs::path base = fs::path(home) / ".local" / "share" / "strata" / "components";
  // Search: shapes/<shape>/engine/<version>/<prog>
  // We need to find any shape/engine combo that contains the program.
  // The component name tells us which shape directory to look in,
  // but the mapping isn't 1:1. Search all shapes.
  if (!fs::exists(base / "shapes")) {
    return "";
  }
  for (const auto &shape_dir : fs::directory_iterator(base / "shapes")) {
    if (!shape_dir.is_directory()) {
      continue;
    }
    fs::path engine_dir = shape_dir.path() / "engine";
    if (!fs::exists(engine_dir)) {
      continue;
    }
    for (const auto &ver_dir : fs::directory_iterator(engine_dir)) {
      if (!ver_dir.is_directory()) {
        continue;
      }
      fs::path candidate = ver_dir.path() / prog;
      if (fs::exists(candidate) && fs::is_regular_file(candidate)) {
        return candidate.string();
      }
    }
  }
  return "";
}
// ---------------------------------------------------------------------------
// strata_config_load
// ---------------------------------------------------------------------------
bool strata_config_load(const std::string &json_path,
                        StrataConfig &out,
                        std::string &err) {
  // Read the file
  std::ifstream f(json_path);
  if (!f) {
    err = "cannot open config file: " + json_path;
    return false;
  }
  std::ostringstream oss;
  oss << f.rdbuf();
  std::string content = oss.str();
  // Parse JSON
  auto doc = json::JsonDoc::parse(content);
  if (!doc.is_valid()) {
    err = "JSON parse error in: " + json_path;
    return false;
  }
  auto root = doc.get_root();
  if (!root.is_object()) {
    err = "config root is not a JSON object";
    return false;
  }
  auto get_str = [&](const char *key) -> std::string {
    std::string val;
    if (root.get_str(key, val)) {
      return val;
    }
    return "";
  };
  // exe: resolve component: references
  std::string exe = get_str("exe");
  if (exe.empty()) {
    err = "config missing 'exe' field";
    return false;
  }
  out.exe_path = strata_resolve_component(exe);
  if (out.exe_path.empty()) {
    err = "failed to resolve exe: " + exe;
    return false;
  }
  // args: can be a string or an array of strings
  std::string args_str;
  if (root.get_str("args", args_str)) {
    out.args = args_str;
  } else {
    std::vector<json::JsonValue> arr;
    if (root.get_array("args", arr)) {
      for (size_t i = 0; i < arr.size(); ++i) {
        if (i > 0) { out.args += " "; }
        out.args += arr[i].get_str();
      }
    }
  }
  // tokenizer
  std::string tok = get_str("tokenizer");
  if (tok.empty()) {
    err = "config missing 'tokenizer' field";
    return false;
  }
  out.tokenizer_path = strata_expand_home(tok);
  // model_name
  out.model_name = get_str("model_name");
  // arch
  out.arch = get_str("arch");
  // cwd (optional)
  out.cwd = get_str("cwd");
  // mtp (optional) — Strata uses "qwen4_mtp" for Qwen4, "mtp" for others
  out.mtp_path = get_str("qwen4_mtp");
  if (out.mtp_path.empty()) {
    out.mtp_path = get_str("mtp");
  }
  // spec (optional, int)
  {
    int val = 0;
    if (root.get_int("spec", val)) {
      out.spec = val;
    }
  }
  // parallel (optional, int)
  {
    int val = 0;
    if (root.get_int("parallel", val)) {
      out.parallel = val;
    }
  }
  // config_path (for diagnostics)
  out.config_path = json_path;
  return true;
}
