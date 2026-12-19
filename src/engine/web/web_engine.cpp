// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#include "web_engine.h"
#include "web_http.h"
#include "util/json.h"
#include "util/logging.h"
#include <sstream>
#include <algorithm>

namespace {
// Extract the text increment from one streamed choice. Streaming dialects put
// the increment under "delta"; some servers use "message". Reasoning models may
// emit "reasoning_content" instead of "content". Returns "" when the choice
// carries no usable text.
string choice_text(const json::JsonValue &choice) {
  for (const char *key : {"delta", "message"}) {
    json::JsonValue part = choice.get_child(key);
    if (!part.is_valid()) {
      continue;
    }
    string content;
    if (part.get_str("content", content) && !content.empty()) {
      return content;
    }
    string reasoning;
    if (part.get_str("reasoning_content", reasoning) && !reasoning.empty()) {
      return reasoning;
    }
  }
  return "";
}
} // anonymous namespace

// ---------------------------------------------------------------------------
// Construction / destruction
// ---------------------------------------------------------------------------
WebEngine::WebEngine() = default;

WebEngine::WebEngine(WebEngine &&other) noexcept
  : _config(std::move(other._config))
  , _config_loaded(other._config_loaded)
  , _temperature(other._temperature)
  , _top_p(other._top_p)
  , _min_p(other._min_p)
  , _top_k(other._top_k)
  , _max_tokens(other._max_tokens)
  , _seed(other._seed)
  , _log_level(other._log_level)
  , _stop_sequences(std::move(other._stop_sequences))
  , _messages(std::move(other._messages))
  , _last_error(std::move(other._last_error))
  , _gen_active(other._gen_active)
  , _finished(other._finished)
  , _tokens_generated(other._tokens_generated)
  , _stream_buffer(std::move(other._stream_buffer))
  , _stream_idx(other._stream_idx) {
  other._config_loaded = false;
  other._gen_active = false;
  other._finished = false;
}

WebEngine::~WebEngine() = default;
void WebEngine::set_config(const WebConfig &config) {
  _config = config;
  _config_loaded = true;
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------
bool WebEngine::load_model(const ModelLoad &load) {
  set_error("");
  _messages.clear();
  _tokens_generated = 0;
  _gen_active = false;
  _finished = false;
  _stream_buffer.clear();
  _stream_idx = 0;
  std::string err;
  if (_config_loaded) {
    // Config was injected via set_config() - nothing further to load.
    if (!_config.validate(err)) {
      set_error("web config invalid: " + err);
      return false;
    }
  } else if (!load.model_path.empty()) {
    // The "model_path" field carries the config file path for web engines.
    if (!web_config_load(load.model_path, _config, err)) {
      set_error("web config load failed: " + err);
      return false;
    }
  } else if (!web_config_from_env(_config, err)) {
    set_error("web config from env failed: " + err);
    return false;
  }
  _config_loaded = true;
  log_write(LEVEL_INFO, "web",
            "connected: url=%s model=%s",
            _config.base_url.c_str(), _config.model_name.c_str());
  return true;
}

void WebEngine::reset() {
  _messages.clear();
  _tokens_generated = 0;
  _gen_active = false;
  _finished = false;
  _stream_buffer.clear();
  _stream_idx = 0;
  set_error("");
}

const char *WebEngine::last_error() const {
  return _last_error.c_str();
}

// ---------------------------------------------------------------------------
// Configuration
// ---------------------------------------------------------------------------
void WebEngine::add_stop(const char *stop) {
  _stop_sequences.push_back(stop);
}
void WebEngine::set_max_tokens(int n) { _max_tokens = n; }
void WebEngine::set_temperature(float v) { _temperature = v; }
void WebEngine::set_top_k(int v) { _top_k = v; }
void WebEngine::set_top_p(float v) { _top_p = v; }
void WebEngine::set_min_p(float v) { _min_p = v; }
void WebEngine::set_penalty_repeat(float) {}
void WebEngine::set_penalty_freq(float) {}
void WebEngine::set_penalty_present(float) {}
void WebEngine::set_penalty_last_n(int32_t) {}
void WebEngine::set_seed(unsigned int v) { _seed = static_cast<int>(v); }
void WebEngine::set_log_level(int level) { _log_level = level; }

// ---------------------------------------------------------------------------
// Generation
// ---------------------------------------------------------------------------
bool WebEngine::add_message(ModelIter &iter, const string &role,
                            const string &content) {
  // Append to conversation history.
  _messages.push_back({role, content});
  // If this is an assistant message, just record it (no request needed).
  if (role == "assistant") {
    return true;
  }
  // For user/system messages, trigger a streaming request.
  _gen_active = true;
  _finished = false;
  _tokens_generated = 0;
  _stream_buffer.clear();
  _stream_idx = 0;
  if (!send_stream_request(iter)) {
    _gen_active = false;
    return false;
  }
  return true;
}

string WebEngine::next(ModelIter &iter) {
  if (_finished || _stream_idx >= _stream_buffer.size()) {
    _finished = true;
    _gen_active = false;
    return "";
  }
  string chunk = _stream_buffer[_stream_idx++];
  _tokens_generated++;
  return chunk;
}

// ---------------------------------------------------------------------------
// Memory (not applicable for remote engines)
// ---------------------------------------------------------------------------
ModelMemoryInfo WebEngine::memory_info() const {
  ModelMemoryInfo info = {};
  info.kv_used = 0;
  info.kv_total = 0;
  info.kv_percent = 0.0f;
  info.vram_used = 0;
  info.vram_total = 0;
  info.vram_percent = 0.0f;
  info.n_layers_total = 0;
  info.n_layers_gpu = 0;
  info.n_layers_cpu = 0;
  info.model_native_max_ctx = 0;
  info.advice = "remote endpoint - no local memory info";
  return info;
}

float WebEngine::memory_kv_percent() const {
  return 0.0f;
}

bool WebEngine::is_memory_flush() const {
  return false;
}

// ---------------------------------------------------------------------------
// Private helpers
// ---------------------------------------------------------------------------
void WebEngine::set_error(const string &msg) {
  _last_error = msg;
}

string WebEngine::build_request_body(bool stream) const {
  json::JsonMutDoc doc;
  yyjson_mut_doc *raw = yyjson_mut_doc_new(nullptr);
  if (!raw) {
    return "{}";
  }
  doc = json::JsonMutDoc(raw);
  json::JsonMutValue root = doc.get_root();
  root.set_str("model", _config.model_name);
  root.set_float("temperature", _temperature);
  root.set_float("top_p", _top_p);
  root.set_int("max_tokens", _max_tokens);
  root.set_bool("stream", stream);
  if (_min_p > 0.0f) {
    root.set_float("min_p", _min_p);
  }
  if (_top_k > 0) {
    root.set_int("top_k", _top_k);
  }
  if (_seed >= 0) {
    root.set_int("seed", _seed);
  }
  // Stop sequences
  if (!_stop_sequences.empty()) {
    root.set_arr("stop", _stop_sequences);
  }
  // Messages array
  json::JsonMutValue msgs = root.set_empty_arr("messages");
  for (const auto &msg : _messages) {
    json::JsonMutValue m = msgs.arr_append_obj();
    m.set_str("role", msg.role);
    m.set_str("content", msg.content);
  }
  return doc.to_string(json::WriteFlag::Compact);
}

bool WebEngine::send_stream_request(ModelIter &iter) {
  string body = build_request_body(true);
  vector<string> headers = {
    "Content-Type: application/json",
    "Accept: text/event-stream",
  };
  if (!_config.api_key.empty()) {
    headers.push_back("Authorization: Bearer " + _config.api_key);
  }
  // Collect streamed chunks into _stream_buffer.
  _stream_buffer.clear();
  _stream_idx = 0;
  _first_raw_line.clear();
  _skipped_lines = 0;
  int status = webhttp::post_stream(
    _config.completions_url(),
    body,
    headers,
    _config.timeout_secs,
    [this](const string &line) -> bool {
      // Record the first payload so an empty response can be explained.
      if (_first_raw_line.empty()) {
        _first_raw_line = line;
      }
      // Parse the SSE JSON payload.
      json::JsonDoc doc = json::parse(line);
      if (!doc.is_valid()) {
        _skipped_lines++;
        return true; // skip malformed lines
      }
      json::JsonValue root = doc.get_root();
      // A server may report a failure inside an already-sent 200 response.
      json::JsonValue err = root.get_child("error");
      if (err.is_valid()) {
        string msg;
        if (err.get_str("message", msg) && !msg.empty()) {
          set_error("server error: " + msg);
        } else {
          set_error("server error in stream");
        }
        return false;
      }
      json::JsonValue choices = root.get_child("choices");
      if (!choices.is_arr()) {
        _skipped_lines++;
        return true;
      }
      vector<json::JsonValue> arr;
      choices.get_array(arr);
      if (arr.empty()) {
        _skipped_lines++;
        return true;
      }
      string content = choice_text(arr[0]);
      if (!content.empty()) {
        _stream_buffer.push_back(content);
      }
      return true;
    });
  if (status == 0) {
    set_error("HTTP transport error");
    return false;
  }
  if (status < 200 || status >= 300) {
    set_error("HTTP error: status " + std::to_string(status));
    return false;
  }
  if (_stream_buffer.empty()) {
    // Explain why nothing usable arrived instead of failing silently.
    log_write(LEVEL_WARNING, "web",
              "empty stream: status=%d skipped=%d first='%s' err='%s'",
              status, _skipped_lines, _first_raw_line.c_str(),
              _last_error.c_str());
    if (_last_error.empty()) {
      set_error("empty response from server");
    }
    return false;
  }
  return true;
}

bool WebEngine::send_blocking_request(ModelIter &iter) {
  string body = build_request_body(false);
  vector<string> headers = {
    "Content-Type: application/json",
  };
  if (!_config.api_key.empty()) {
    headers.push_back("Authorization: Bearer " + _config.api_key);
  }
  webhttp::HttpResponse resp = webhttp::post(
    _config.completions_url(),
    body,
    headers,
    _config.timeout_secs);
  if (!resp.success()) {
    if (!resp.error.empty()) {
      set_error("HTTP error: " + resp.error);
    } else {
      set_error("HTTP status " + std::to_string(resp.status_code));
    }
    return false;
  }
  // Parse the non-streaming response.
  json::JsonDoc doc = json::parse(resp.body);
  if (!doc.is_valid()) {
    set_error("invalid JSON response");
    return false;
  }
  json::JsonValue root = doc.get_root();
  json::JsonValue choices = root.get_child("choices");
  if (!choices.is_arr()) {
    set_error("no choices in response");
    return false;
  }
  vector<json::JsonValue> arr;
  choices.get_array(arr);
  if (arr.empty()) {
    set_error("empty choices array");
    return false;
  }
  string content = choice_text(arr[0]);
  if (!content.empty()) {
    _stream_buffer.push_back(content);
  }
  _stream_idx = 0;
  return true;
}
