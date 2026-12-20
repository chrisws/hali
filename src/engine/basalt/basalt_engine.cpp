// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// basalt_engine.cpp - Basalt inference engine implementation
//
// Drives the `basalt serve` binary over a line-based pipe protocol.
// Protocol: INFO k=v (metadata), READY (ready), GEN (generation),
//           DONE <stats> (complete), ERR <type> (error), STOP (abort).
#include "basalt_engine.h"
#include <cstring>
#include <sstream>
#include <algorithm>

// ---------------------------------------------------------------------------
// Static helpers
// ---------------------------------------------------------------------------
static hali::ChatDialect arch_to_dialect(const std::string &arch) {
  if (arch.find("qwen") != std::string::npos) {
    return hali::ChatDialect::QWEN;
  }
  if (arch.find("glm") != std::string::npos) {
    return hali::ChatDialect::GLM4;
  }
  if (arch.find("joyai") != std::string::npos || arch.find("deepseek") != std::string::npos) {
    return hali::ChatDialect::JOYAI;
  }
  return hali::ChatDialect::CASED;
}

static hali::PretokType arch_to_pretok(const std::string &arch) {
  if (arch.find("qwen") != std::string::npos) {
    return hali::PretokType::QWEN35;
  }
  if (arch.find("glm") != std::string::npos) {
    return hali::PretokType::GLM4;
  }
  return hali::PretokType::CASED;
}

// ---------------------------------------------------------------------------
// Construction / destruction
// ---------------------------------------------------------------------------
BasaltEngine::BasaltEngine() = default;

BasaltEngine::~BasaltEngine() {
  if (_pipe.alive()) {
    _pipe.kill(2000);
  }
}

void BasaltEngine::set_config(const BasaltConfig &config) {
  _config = config;
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------
bool BasaltEngine::load_model(const ModelLoad &load) {
  std::string err;
  if (!_config.validate(err)) {
    _error = "Invalid config: " + err;
    return false;
  }

  // Spawn the serve process
  auto argv = _config.argv();
  if (argv.empty()) {
    _error = "Empty argv from config";
    return false;
  }

  if (!_pipe.spawn(argv)) {
    _error = "Spawn failed: " + _pipe.error();
    return false;
  }

  // Wait for READY signal
  if (!wait_for_ready(60000)) {
    _error = "Timeout waiting for READY";
    _pipe.kill(2000);
    return false;
  }

  _loaded = true;
  _flush_needed = false;
  _gen_active = false;
  _gen_tokens = 0;
  _stop_matcher.reset();
  _chat_template.set_dialect(arch_to_dialect(_config.arch));

  // Load the tokenizer from the model pack
  if (!_config.model_pack.empty()) {
    if (!_tokenizer.load(_config.model_pack, arch_to_pretok(_config.arch))) {
      _error = "Tokenizer load failed: " + _tokenizer.error();
      _pipe.kill(2000);
      _loaded = false;
      return false;
    }
  }
  return true;
}

void BasaltEngine::reset() {
  if (_pipe.alive()) {
    send_command("RESET");
  }
  _stops.clear();
  _messages.clear();
  _gen_active = false;
  _gen_tokens = 0;
  _stop_matcher.clear_stops();
  _stop_matcher.reset();
  _flush_needed = false;
}

const char *BasaltEngine::last_error() const {
  return _error.c_str();
}

// ---------------------------------------------------------------------------
// Configuration
// ---------------------------------------------------------------------------
void BasaltEngine::add_stop(const char *stop) {
  if (stop && *stop) {
    _stops.emplace_back(stop);
  }
}

void BasaltEngine::set_max_tokens(int n) {
  _max_tokens = n;
}

void BasaltEngine::set_temperature(float v) {
  _temperature = v;
}

void BasaltEngine::set_top_k(int v) {
  _top_k = v;
}

void BasaltEngine::set_top_p(float v) {
  _top_p = v;
}

void BasaltEngine::set_min_p(float v) {
  _min_p = v;
}

void BasaltEngine::set_penalty_repeat(float v) {
  _penalty_repeat = v;
}

void BasaltEngine::set_penalty_freq(float v) {
  _penalty_freq = v;
}

void BasaltEngine::set_penalty_present(float v) {
  _penalty_present = v;
}

void BasaltEngine::set_penalty_last_n(int32_t v) {
  _penalty_last_n = v;
}

void BasaltEngine::set_seed(unsigned int v) {
  _seed = v;
}

void BasaltEngine::set_log_level(int level) {
  _log_level = level;
}

// ---------------------------------------------------------------------------
// Generation
// ---------------------------------------------------------------------------
bool BasaltEngine::add_message(ModelIter &iter, const string &role,
                                const string &content) {
  hali::ChatRole cr;
  if (role == "system") {
    cr = hali::ChatRole::SYSTEM;
  } else if (role == "user") {
    cr = hali::ChatRole::USER;
  } else if (role == "assistant") {
    cr = hali::ChatRole::ASSISTANT;
  } else if (role == "tool") {
    cr = hali::ChatRole::TOOL;
  } else {
    cr = hali::ChatRole::USER;
  }
  _messages.emplace_back(cr, content);
  return true;
}

string BasaltEngine::next(ModelIter &iter) {
  if (!_loaded || !_pipe.alive()) {
    iter._has_next = false;
    return "";
  }

  // First call for a prompt: send the GEN request and arm the stop matcher.
  if (!_gen_active) {
    if (_messages.empty()) {
      iter._has_next = false;
      return "";
    }
    if (!begin_generation()) {
      iter._has_next = false;
      return "";
    }
  }

  return read_gen_chunk(iter);
}

bool BasaltEngine::begin_generation() {
  sync_stops();
  _stop_matcher.reset();
  _gen_tokens = 0;

  std::string prompt = _chat_template.render(_messages, true);
  _messages.clear();

  if (!send_gen_request(prompt, _max_tokens)) {
    return false;
  }

  _gen_active = true;
  return true;
}

void BasaltEngine::end_generation() {
  _gen_active = false;
  _gen_tokens = 0;
  _stop_matcher.reset();
}

void BasaltEngine::sync_stops() {
  _stop_matcher.clear_stops();
  for (const auto &stop : _stops) {
    _stop_matcher.add_stop(stop);
  }
  for (const auto &stop : _chat_template.stop_texts()) {
    _stop_matcher.add_stop(stop);
  }
}

// ---------------------------------------------------------------------------
// Memory reporting
// ---------------------------------------------------------------------------
ModelMemoryInfo BasaltEngine::memory_info() const {
  ModelMemoryInfo info{};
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
  info.advice = "Basalt engine (memory reporting not implemented)";
  return info;
}

float BasaltEngine::memory_kv_percent() const {
  return 0.0f;
}

bool BasaltEngine::is_memory_flush() const {
  return _flush_needed;
}

// ---------------------------------------------------------------------------
// Protocol helpers
// ---------------------------------------------------------------------------
bool BasaltEngine::send_command(const std::string &cmd) {
  return _pipe.write_line(cmd);
}

bool BasaltEngine::read_response(std::string &line, int timeout_ms) {
  return _pipe.read_line(line, timeout_ms);
}

bool BasaltEngine::wait_for_ready(int timeout_ms) {
  auto start = std::chrono::steady_clock::now();
  std::string line;

  while (true) {
    int elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now() - start).count();
    if (elapsed > timeout_ms) {
      return false;
    }

    int remaining = timeout_ms - elapsed;
    if (!_pipe.read_line(line, remaining)) {
      if (!_pipe.alive()) {
        _error = "Process exited before READY";
        return false;
      }
      continue;
    }

    // Parse INFO lines for metadata
    if (line.rfind("INFO ", 0) == 0) {
      // INFO k=v - metadata about the model
      continue;
    }

    // READY signal
    if (line == "READY" || line.rfind("READY ", 0) == 0) {
      return true;
    }

    // Error
    if (line.rfind("ERR ", 0) == 0) {
      handle_error(line);
      return false;
    }
  }
}

bool BasaltEngine::parse_done_line(const std::string &line, int &tokens,
                                     std::string &finish) {
  // DONE <n> <prompt> <pms> <dms> <finish> <accepted> <offered>
  if (line.rfind("DONE ", 0) != 0) {
    return false;
  }

  std::istringstream iss(line.substr(5));
  iss >> tokens;
  // Skip prompt, pms, dms
  std::string skip;
  iss >> skip >> skip >> skip;
  iss >> finish;
  return true;
}

void BasaltEngine::handle_error(const std::string &line) {
  // ERR <type> [message]
  if (line.rfind("ERR ", 0) == 0) {
    _error = line.substr(4);
  } else {
    _error = line;
  }
}

// ---------------------------------------------------------------------------
// Generation protocol
// ---------------------------------------------------------------------------
bool BasaltEngine::send_gen_request(const std::string &prompt, int max_tokens) {
  // Build GEN command with key=value parameters
  std::ostringstream cmd;
  cmd << "GEN prompt=" << prompt
      << " max_tokens=" << max_tokens
      << " temperature=" << _temperature
      << " top_k=" << _top_k
      << " top_p=" << _top_p
      << " min_p=" << _min_p;

  if (_penalty_repeat != 1.0f) {
    cmd << " repeat_penalty=" << _penalty_repeat;
  }
  if (_penalty_freq != 0.0f) {
    cmd << " freq_penalty=" << _penalty_freq;
  }
  if (_penalty_present != 0.0f) {
    cmd << " present_penalty=" << _penalty_present;
  }
  if (_seed != 0) {
    cmd << " seed=" << _seed;
  }

  return send_command(cmd.str());
}

string BasaltEngine::read_gen_chunk(ModelIter &iter) {
  std::string line;

  while (true) {
    if (!_pipe.read_line(line, 30000)) {
      if (!_pipe.alive()) {
        _error = "Process exited during generation";
        end_generation();
        iter._has_next = false;
        return "";
      }
      continue;
    }

    // DONE <n> <prompt> <pms> <dms> <finish> <accepted> <offered>
    int tokens = 0;
    std::string finish;
    if (parse_done_line(line, tokens, finish)) {
      std::string tail = _stop_matcher.flush();
      end_generation();
      iter._has_next = false;
      iter._last_word = tail;
      return tail;
    }

    // ERR <type> [message]
    if (line.rfind("ERR ", 0) == 0) {
      handle_error(line);
      end_generation();
      iter._has_next = false;
      return "";
    }

    // Anything else (INFO, STATS, blank) is protocol chatter, not text.
    if (line.empty()) {
      continue;
    }

    // Tool-call fetching asks the engine to ignore stop sequences.
    if (iter._ignore_stop) {
      iter._last_word = line;
      iter._tokens_generated = ++_gen_tokens;
      return line;
    }

    std::string emit;
    if (_stop_matcher.feed(line, emit)) {
      send_command("STOP");
      end_generation();
      iter._has_next = false;
      iter._last_word = emit;
      return emit;
    }

    // Nothing safe to emit yet: the tail may still complete a stop sequence.
    if (emit.empty()) {
      continue;
    }

    if (++_gen_tokens >= _max_tokens) {
      send_command("STOP");
      std::string tail = _stop_matcher.flush();
      end_generation();
      iter._has_next = false;
      iter._last_word = emit + tail;
      return emit + tail;
    }

    iter._last_word = emit;
    iter._tokens_generated = _gen_tokens;
    iter._has_next = true;
    return emit;
  }
}