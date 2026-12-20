// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// basalt_config.h - Basalt connector run-config loader
//
// Reads a Basalt run-config JSON file: the single source of truth for the
// serve binary path, spawn arguments, model pack, model name, architecture
// and pretokenizer dialect. Unlike the Strata config there is no
// `component:` resolver - Basalt ships as one tree, so paths are literal.
#ifndef BASALT_CONFIG_H
#define BASALT_CONFIG_H

#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Pretokenizer dialects Basalt can select (see src/program/tokenizer/).
// ---------------------------------------------------------------------------
extern const char *const kBasaltPretoks[];
extern const int kBasaltPretokCount;

// ---------------------------------------------------------------------------
// Split a command string into argv on whitespace, honouring single and double
// quotes. Used by BasaltPipe::spawn_cmd and BasaltConfig::argv.
// ---------------------------------------------------------------------------
std::vector<std::string> basalt_split_args(const std::string &cmd);

// Expand a leading `~` to $HOME. Returns the input unchanged if it does not
// start with `~` or $HOME is unset.
std::string basalt_expand_home(const std::string &path);

// ---------------------------------------------------------------------------
// BasaltConfig - parsed run-config values
// ---------------------------------------------------------------------------
struct BasaltConfig {
  // Resolved absolute path to the serve binary
  std::string exe_path;
  // Raw argument string from the config (kept for diagnostics)
  std::string args;
  // Parsed argument list; takes precedence over `args` when non-empty
  std::vector<std::string> arg_list;
  // Absolute path to the .basalt model pack
  std::string model_pack;
  // Model display name
  std::string model_name;
  // Architecture identifier (qwen35, glm4, deepseek41, ...)
  std::string arch;
  // Working directory (optional)
  std::string cwd;
  // Pretokenizer dialect: qwen35 | glm4 | joyai (empty = engine default)
  std::string pretok;
  // Basalt log level (0=quiet .. 3=verbose)
  int log_level = 1;
  // Raw config file path (for diagnostics)
  std::string config_path;

  // Build the spawn argv: exe_path followed by the parsed arguments.
  // Returns an empty vector when exe_path is unset.
  std::vector<std::string> argv() const;
  // Validate required fields. Returns true if valid; `err` explains otherwise.
  bool validate(std::string &err) const;
};

// ---------------------------------------------------------------------------
// Load a Basalt run-config JSON file.
// Fields: exe_path, args (string or array), model_pack, model_name, arch,
//         cwd, pretok, log_level.
// Returns true on success; `err` receives a message on failure.
// ---------------------------------------------------------------------------
bool basalt_config_load(const std::string &json_path, BasaltConfig &out,
                        std::string &err);

// ---------------------------------------------------------------------------
// Load a Basalt run-config from environment variables.
//   HALI_BASALT_EXE   - serve binary path (required)
//   HALI_BASALT_PACK  - model pack path (optional)
//   HALI_BASALT_MODEL - model display name (optional)
//   HALI_BASALT_ARCH  - architecture (optional)
//   HALI_BASALT_ARGS  - spawn arguments (optional)
//   HALI_BASALT_CWD   - working directory (optional)
//   HALI_BASALT_PRETOK- pretokenizer dialect (optional)
//   HALI_BASALT_LOG   - log level (optional)
// Returns true on success; `err` receives a message on failure.
// ---------------------------------------------------------------------------
bool basalt_config_from_env(BasaltConfig &out, std::string &err);

#endif // BASALT_CONFIG_H