// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// basalt_engine.h - Basalt inference engine implementation
//
// Implements the Engine interface by driving the `basalt serve` binary
// over a line-based pipe protocol. Handles model loading, generation,
// stop sequences, and memory reporting.
#ifndef BASALT_ENGINE_H
#define BASALT_ENGINE_H

#include <memory>
#include <string>
#include <vector>

#include "engine.h"
#include "basalt_config.h"
#include "basalt_pipe.h"
#include "basalt_stop_matcher.h"
#include "basalt_chat_template.h"
#include "basalt_tokenizer.h"

// ---------------------------------------------------------------------------
// BasaltEngine - Engine implementation using Basalt serve process
// ---------------------------------------------------------------------------
struct BasaltEngine : public Engine {
  BasaltEngine();
  ~BasaltEngine() override;

  // --- lifecycle -----------------------------------------------------------
  bool load_model(const ModelLoad &load) override;
  void reset() override;
  const char *last_error() const override;

  // --- configuration -------------------------------------------------------
  void add_stop(const char *stop) override;
  void set_max_tokens(int n) override;
  void set_temperature(float v) override;
  void set_top_k(int v) override;
  void set_top_p(float v) override;
  void set_min_p(float v) override;
  void set_penalty_repeat(float v) override;
  void set_penalty_freq(float v) override;
  void set_penalty_present(float v) override;
  void set_penalty_last_n(int32_t v) override;
  void set_seed(unsigned int v) override;
  void set_log_level(int level) override;

  // --- generation ----------------------------------------------------------
  bool add_message(ModelIter &iter, const string &role, const string &content) override;
  string next(ModelIter &iter) override;

  // --- memory --------------------------------------------------------------
  ModelMemoryInfo memory_info() const override;
  float memory_kv_percent() const override;
  bool is_memory_flush() const override;

  // --- capabilities --------------------------------------------------------
  bool supports_rag() const override { return false; }
  bool supports_mtp_tuning() const override { return false; }
  bool supports_kv_control() const override { return false; }

  // --- configuration access ------------------------------------------------
  void set_config(const BasaltConfig &config);
  const BasaltConfig &config() const { return _config; }

private:
  // Protocol helpers
  bool send_command(const std::string &cmd);
  bool read_response(std::string &line, int timeout_ms = 30000);
  bool wait_for_ready(int timeout_ms = 60000);
  bool parse_done_line(const std::string &line, int &tokens, std::string &finish);
  void handle_error(const std::string &line);

  // Generation state
  bool send_gen_request(const std::string &prompt, int max_tokens);
  bool begin_generation();
  void end_generation();
  void sync_stops();
  string read_gen_chunk(ModelIter &iter);

  // State
  BasaltConfig _config;
  BasaltPipe _pipe;
  std::string _error;
  std::vector<std::string> _stops;
  std::vector<hali::ChatMessage> _messages;
  hali::BasaltChatTemplate _chat_template;
  hali::BasaltTokenizer _tokenizer;
  int _max_tokens = 512;
  float _temperature = 0.7f;
  int _top_k = 40;
  float _top_p = 0.9f;
  float _min_p = 0.05f;
  float _penalty_repeat = 1.0f;
  float _penalty_freq = 0.0f;
  float _penalty_present = 0.0f;
  int32_t _penalty_last_n = 256;
  unsigned int _seed = 0;
  int _log_level = 1;
  bool _loaded = false;
  bool _flush_needed = false;

  bool _gen_active = false;           // a GEN request is in flight
  int _gen_tokens = 0;                // tokens emitted for current request
  hali::BasaltStopMatcher _stop_matcher;  // incremental stop-sequence matching
};

#endif // BASALT_ENGINE_H