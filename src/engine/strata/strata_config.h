// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// strata_config.h - Strata run-config loader and component path resolver
//
// Reads a Strata run-config JSON file (the single source of truth for
// binary path, spawn args, tokenizer path, model name, and architecture).
// Resolves `component:<name>/<prog>` references to actual filesystem
// paths under ~/.local/share/strata/components/.
#ifndef STRATA_CONFIG_H
#define STRATA_CONFIG_H
#include <string>
#include <vector>
// ---------------------------------------------------------------------------
// StrataConfig - parsed run-config values
// ---------------------------------------------------------------------------
struct StrataConfig {
  // Resolved absolute path to the inference binary
  std::string exe_path;
  // Spawn arguments (e.g. "--model /path --ple-gguf /path --max-ctx 131072 --kv int8")
  std::string args;
  // Absolute path to the tokenizer directory
  std::string tokenizer_path;
  // Model display name
  std::string model_name;
  // Architecture identifier
  std::string arch;
  // Working directory (optional)
  std::string cwd;
  // MTP model path (optional; auto-detected if empty)
  std::string mtp_path;
  // Speculative window size (0 = engine default)
  int spec = 0;
  // Parallel batch slots (0 = engine default)
  int parallel = 0;
  // Raw config file path (for diagnostics)
  std::string config_path;
};
// ---------------------------------------------------------------------------
// Load a Strata run-config JSON file.
// Returns true on success; `err` receives a message on failure.
// ---------------------------------------------------------------------------
bool strata_config_load(const std::string &json_path,
                        StrataConfig &out,
                        std::string &err);
// ---------------------------------------------------------------------------
// Resolve a `component:<name>/<prog>` reference to an absolute path.
// Looks under ~/.local/share/strata/components/ for a matching
// shapes/<shape>/engine/<version>/<prog> entry.
// Returns empty string if not found.
// ---------------------------------------------------------------------------
std::string strata_resolve_component(const std::string &reference);
// ---------------------------------------------------------------------------
// Expand ~ to $HOME in a path string.
// ---------------------------------------------------------------------------
std::string strata_expand_home(const std::string &path);
#endif // STRATA_CONFIG_H