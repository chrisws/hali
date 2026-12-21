// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#ifndef CONFIG_H
#define CONFIG_H

#include <string>
#include <vector>
#include <filesystem>
#include "engine.h"
#include "run_allowed.h"
#include "web/web_config.h"
#include "engine/basalt/basalt_config.h"

namespace fs = std::filesystem;

//
// Returns the input history file path: <sandbox>/.hali/history.txt
//
std::string history_path(const std::string &sandbox);

//
// Returns the usage log file path: <sandbox>/.hali/usage_log.json
//
std::string usage_log_path(const std::string &sandbox);

//
// HaliConfig
//
struct HaliConfig {
  explicit HaliConfig();
  ~HaliConfig() = default;

  std::string build_system_prompt() const;
  std::string introspect() const;
  std::string settings_path() const;
  std::string kv_preset_to_string() const;
  bool save_settings() const;
  void load_settings();
  void set_config(const std::string &config);

  // Returns 0=ok, 1=unknown key, 2=parse error
  int set_value(const std::string &key, const std::string &val,
                bool &needs_reparam, std::string &msg);

  std::string model_path_;
  std::string embed_path_;
  bool  enabled_backups_ = false;
  std::string sandbox_;       // not a recorded setting
  std::string override_path_; // optional -c override; empty means use settings.json

  float min_p_          = 0.0f;
  float penalty_freq_   = 0.0f;
  float penalty_present_= 0.0f;
  float penalty_repeat_ = 1.0f;
  float rope_freq_scale_= 0.0f;
  float temperature_    = 0.6f;
  float top_p_          = 0.95f;
  bool  offload_kqv_    = true;
  bool  permission_prompt_ = false;
  bool  disable_run_      = false;
  bool  disable_curl_     = false;
  bool  disable_move_     = false;
  bool  disable_save_on_exit_ = false;
  bool  thinking_       = true;
  int   log_level_      = 5; // GGML_LOG_LEVEL_CONT
  int   n_batch_        = 512;
  int   n_ubatch_       = 0;
  int   n_ctx_          = 65536;
  int   n_gpu_layers_   = 32;
  int   n_threads_      = 0;
  int   n_threads_batch_= 0;
  int   load_mode_      = -1;  // -1=AUTO, 0=NONE, 1=MMAP, 2=MLOCK, 3=MMAP_MLOCK, 4=DIRECT_IO
  int   lazy_mode_      = 1;   // 0=OFF, 1=AUTO, 2=ON
  int   moe_cache_mib_  = 0;   // MoE expert cache size in MiB, 0=disabled
  float moe_cache_cpu_share_ = 0.0f; // share of misses on CPU, 0..1
  int   n_cpu_moe_      = 0;   // MoE layers forced to CPU (0=auto)
  float hw_upload_bw_   = 0.0f; // probed PCIe host->GPU GiB/s, 0 = use default
  float hw_cpu_bw_      = 0.0f; // probed CPU memory GiB/s, 0 = use default
  bool  hw_measured_    = false; // true when the figures above were probed
  int   penalty_last_n_ = 256;
  int   rag_top_k_      = 5;
  bool  rag_enabled_    = true;
  int   top_k_          = 20;
  bool  web_enabled_    = false;
  int   web_port_       = 8080;
  // Remote engine (OpenAI-compatible HTTP endpoint).
  // Independent of web_enabled_, which controls the GUI web display.
  bool  remote_enabled_ = false;
  std::string remote_base_url_;
  std::string remote_api_key_;
  std::string remote_model_;
  int   remote_timeout_secs_      = 120;
  std::string remote_endpoint_path_ = "/chat/completions";
  std::string remote_models_path_   = "/models";
  // Basalt connector engine (external process).
  bool  basalt_enabled_ = false;
  std::string basalt_exe_path_;
  std::string basalt_args_;
  std::string basalt_model_pack_;
  std::string basalt_arch_;
  std::string basalt_cwd_;
  std::string basalt_pretok_;
  int   basalt_log_level_ = 1;
  int   mtp_n_max_      = 3;
  int   mtp_n_min_      = 0;
  float mtp_p_min_      = 0.0f;
  float mtp_pos_threshold_ = 0.30f;
  bool  mtp_enabled_    = true;
  bool  mtp_adaptive_   = true;

  // MCP (plan 12)
  std::string mcp_host_;
  int   mcp_port_       = 0;

  // Logging (plan 12)
  std::string log_level_str_ = "1";
  std::string log_file_;
  std::string log_filter_;
  bool  log_erase_ = false;

  // Suffix (n-gram) drafting (plan 08)
  bool  suffix_enabled_ = true;
  int   suffix_ngram_   = 4;
  int   suffix_max_draft_ = 2;

  // Ngram self-speculative decoding
  bool  ngram_spec_enabled_  = false;
  int   ngram_spec_n_        = 12;  // ngram size for lookup (size_n)
  int   ngram_spec_m_        = 48;  // mgram size for speculative tokens (size_m)
  int   ngram_spec_min_hits_ = 1;   // minimum hits for a match

  // Audio (plan 11)
  bool  audio_enabled_     = false;
  float audio_volume_      = 0.5f;
  bool  audio_tool_tick_   = false;
  bool  audio_user_prompt_ = false;
  bool  audio_multi_track_ = false;
  std::string audio_theme_ = "hali";

  // Validation gates (disable validate calls for capable models)
  bool  disable_write_validate_ = false;
  bool  disable_patch_validate_ = false;
  bool  disable_overwrite_validate_ = false;
  int   val_write_size_warn_ = 1000;

  KVCachePreset kv_preset_ = KVCachePreset::Compact;
  std::string session_key_;

  // Context extension (relevant when VRAM caps n_ctx)
  // NONE / LINEAR / YARN / LONGROPE
  int rope_scaling_type_ = 0;

  // TOOL:RUN allowlist - if non-empty, only these program base names may run.
  // Empty means "allow anything inside the sandbox" (original behaviour).
  std::vector<std::string> run_allowed_;

  // External tool paths (tools section in settings.json)
  std::string adb_path_;
  std::vector<std::string> knowledge_files_;
  std::vector<std::string> rag_files_;

  // Files auto-discovered at startup; excluded from settings.json persistence.
  static const std::vector<std::string> AUTO_KNOWLEDGE_FILES;

  // Extra directories allowed for read-only access (READ, SEARCH, LIST, EXISTS)
  std::vector<std::string> extra_dirs_;
  RunAllowed user_run_allowed_;

  // MCP support
  std::string mcp_context_;
  std::vector<std::string> mcp_filter_;

  // Active modes (runtime-only, not persisted)
  struct ModeState {
    bool web       = false;
    bool music     = false;
    bool audio     = false;
    bool knowledge = false;
  } modes_;

  static std::string gui_help();
  std::string mode_string() const;
  // Build a WebConfig from the remote_* settings.
  // Callers should check remote_enabled_ and validate() before use.
  WebConfig remote_config() const;

  // Build a BasaltConfig from the basalt_* settings.
  // Callers should check basalt_enabled_ and validate() before use.
  BasaltConfig basalt_config() const;

private:
  static std::string prompt_file_ops();
  static std::string prompt_interaction();
  std::string prompt_identity() const;
  std::string prompt_core() const;
  std::string prompt_project_context() const;
  std::string prompt_audio() const;
  std::string prompt_web() const;
  std::string prompt_knowledge() const;
  std::string prompt_rag() const;
};


#endif
