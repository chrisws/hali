// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// web_engine.h - Web endpoint Engine implementation
//
// Connects to a remote OpenAPI-style inference endpoint
// (OpenAI-compatible /v1/chat/completions) over HTTP.
// No local model loading or tokenization is performed;
// all inference happens on the remote server.

#ifndef WEB_ENGINE_H
#define WEB_ENGINE_H
#include "engine.h"
#include "web_config.h"
#include <memory>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// WebEngine - HTTP-based Engine implementation for remote endpoints
// ---------------------------------------------------------------------------
struct WebEngine : public Engine {
  WebEngine();
  ~WebEngine() override;
  // non-copyable, movable
  WebEngine(const WebEngine &) = delete;
  WebEngine &operator=(const WebEngine &) = delete;
  WebEngine(WebEngine &&other) noexcept;
  // Inject connection parameters directly (e.g. from settings.json).
  // Once set, load_model() uses this config and ignores model_path/env.
  void set_config(const WebConfig &config);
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
  bool add_message(ModelIter &iter, const string &role,
                   const string &content) override;
  string next(ModelIter &iter) override;
  // --- memory --------------------------------------------------------------
  ModelMemoryInfo memory_info() const override;
  float memory_kv_percent() const override;
  bool is_memory_flush() const override;
  // --- capabilities --------------------------------------------------------
  bool supports_rag() const override { return false; }
  bool supports_mtp_tuning() const override { return false; }
  bool supports_kv_control() const override { return false; }
private:
  // Build the JSON request body for a chat completion.
  string build_request_body(bool stream) const;
  // Send a streaming chat completion request.
  // Returns true on success; sets _last_error on failure.
  bool send_stream_request(ModelIter &iter);
  // Send a non-streaming chat completion request (for testing / fallback).
  bool send_blocking_request(ModelIter &iter);
  // Set an error message.
  void set_error(const string &msg);
  // --- configuration state -------------------------------------------------
  WebConfig _config;
  bool _config_loaded = false;
  // --- sampling parameters -------------------------------------------------
  float _temperature = 0.8f;
  float _top_p = 0.95f;
  float _min_p = 0.0f;
  int   _top_k = 40;
  int   _max_tokens = 2048;
  int   _seed = -1;
  int   _log_level = 0;
  vector<string> _stop_sequences;
  // --- conversation state --------------------------------------------------
  struct ChatMessage {
    string role;
    string content;
  };
  vector<ChatMessage> _messages;
  // --- generation state ----------------------------------------------------
  string _last_error;
  bool   _gen_active = false;
  bool   _finished = false;
  int    _tokens_generated = 0;
  // Streaming buffer: remaining chunks from the current response.
  vector<string> _stream_buffer;
  size_t _stream_idx = 0;
  // Diagnostics for the current stream: the first raw SSE payload seen and
  // the count of lines that could not be parsed. Used to explain an empty
  // response instead of failing silently.
  string _first_raw_line;
  int    _skipped_lines = 0;
};
#endif // WEB_ENGINE_H
