// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// basalt_config_test.cpp - run-config loader and argv builder tests
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <unistd.h>

#include "basalt_config.h"

namespace {

// Write `content` to a fresh temp file and return its path. The caller owns
// the returned string and must unlink it.
std::string write_temp_json(const std::string &name, const std::string &content) {
  char tmpl[] = "/tmp/hali_basalt_cfg_XXXXXX";
  int fd = ::mkstemp(tmpl);
  assert(fd >= 0);
  std::string path = tmpl;
  std::ofstream out(path);
  out << content;
  out.close();
  ::close(fd);
  (void)name;
  return path;
}

void test_split_args() {
  auto plain = basalt_split_args("--pack /models/a.basalt --max-ctx 32768");
  assert(plain.size() == 4);
  assert(plain[0] == "--pack");
  assert(plain[1] == "/models/a.basalt");
  assert(plain[3] == "32768");

  auto quoted = basalt_split_args("--pack \"/models/my model.basalt\"");
  assert(quoted.size() == 2);
  assert(quoted[1] == "/models/my model.basalt");

  auto single = basalt_split_args("--cwd '/tmp/work dir'");
  assert(single.size() == 2);
  assert(single[1] == "/tmp/work dir");

  assert(basalt_split_args("").empty());
  assert(basalt_split_args("   ").empty());
}

void test_expand_home() {
  const char *home = std::getenv("HOME");
  assert(home != nullptr);
  std::string expanded = basalt_expand_home("~/models/a.basalt");
  assert(expanded == std::string(home) + "/models/a.basalt");
  // A bare "~user" form is left alone.
  assert(basalt_expand_home("~other/x") == "~other/x");
  // Absolute paths pass through untouched.
  assert(basalt_expand_home("/models/a.basalt") == "/models/a.basalt");
}

void test_load_string_args() {
  std::string path = write_temp_json("string_args", R"JSON({
    "exe_path": "/usr/local/bin/basalt-serve",
    "args": "--pack /models/a.basalt --max-ctx 32768",
    "model_pack": "/models/a.basalt",
    "model_name": "qwen3.5-9b",
    "arch": "qwen35",
    "pretok": "qwen35",
    "log_level": 2
  })JSON");
  BasaltConfig cfg;
  std::string err;
  assert(basalt_config_load(path, cfg, err));
  assert(cfg.exe_path == "/usr/local/bin/basalt-serve");
  assert(cfg.model_pack == "/models/a.basalt");
  assert(cfg.model_name == "qwen3.5-9b");
  assert(cfg.arch == "qwen35");
  assert(cfg.pretok == "qwen35");
  assert(cfg.log_level == 2);
  assert(cfg.config_path == path);
  auto argv = cfg.argv();
  assert(argv.size() == 5);
  assert(argv[0] == "/usr/local/bin/basalt-serve");
  assert(argv[1] == "--pack");
  assert(argv[4] == "32768");
  ::unlink(path.c_str());
}

void test_load_array_args() {
  std::string path = write_temp_json("array_args", R"JSON({
    "exe_path": "basalt-serve",
    "args": ["--pack", "/models/b.basalt", "--kv", "int8"]
  })JSON");
  BasaltConfig cfg;
  std::string err;
  assert(basalt_config_load(path, cfg, err));
  assert(cfg.arg_list.size() == 4);
  auto argv = cfg.argv();
  assert(argv.size() == 5);
  assert(argv[2] == "/models/b.basalt");
  assert(argv[4] == "int8");
  ::unlink(path.c_str());
}

void test_argv_prefers_arg_list() {
  BasaltConfig cfg;
  cfg.exe_path = "/bin/true";
  cfg.args = "--ignored";
  cfg.arg_list = {"--used"};
  auto argv = cfg.argv();
  assert(argv.size() == 2);
  assert(argv[1] == "--used");
  // No exe_path means no argv at all.
  BasaltConfig empty;
  assert(empty.argv().empty());
}

void test_missing_exe_fails() {
  std::string path = write_temp_json("no_exe", R"JSON({"model_name": "x"})JSON");
  BasaltConfig cfg;
  std::string err;
  assert(!basalt_config_load(path, cfg, err));
  assert(err == "exe_path is empty");
  ::unlink(path.c_str());
}

void test_bad_pretok_fails() {
  std::string path = write_temp_json("bad_pretok",
                                     R"JSON({"exe_path": "/bin/true", "pretok": "nope"})JSON");
  BasaltConfig cfg;
  std::string err;
  assert(!basalt_config_load(path, cfg, err));
  assert(!err.empty());
  ::unlink(path.c_str());
}

void test_missing_file_fails() {
  BasaltConfig cfg;
  std::string err;
  assert(!basalt_config_load("/tmp/definitely-not-here.json", cfg, err));
  assert(err.find("cannot open") != std::string::npos);
}

void test_defaults() {
  std::string path = write_temp_json("defaults", R"JSON({"exe_path": "/bin/true"})JSON");
  BasaltConfig cfg;
  std::string err;
  assert(basalt_config_load(path, cfg, err));
  assert(cfg.log_level == 1);
  assert(cfg.pretok.empty());
  assert(cfg.cwd.empty());
  ::unlink(path.c_str());
}

} // namespace

void run_basalt_config_tests() {
  test_split_args();
  test_expand_home();
  test_load_string_args();
  test_load_array_args();
  test_argv_prefers_arg_list();
  test_missing_exe_fails();
  test_bad_pretok_fails();
  test_missing_file_fails();
  test_defaults();
}