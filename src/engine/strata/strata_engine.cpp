// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#include "strata_engine.h"
#include "util/logging.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <algorithm>
#include <climits>
#include <filesystem>
// ---------------------------------------------------------------------------
// Construction / destruction
// ---------------------------------------------------------------------------
StrataEngine::StrataEngine() = default;
StrataEngine::StrataEngine(StrataEngine &&other) noexcept
  : _pipe(std::move(other._pipe))
  , _config(std::move(other._config))
  , _bpe(std::move(other._bpe))
  , _bpe_loaded(other._bpe_loaded)
  , _info(std::move(other._info))
  , _sampling(other._sampling)
  , _max_tokens(other._max_tokens)
  , _tokens_generated(other._tokens_generated)
  , _gen_active(other._gen_active)
  , _prompt_sent(other._prompt_sent)
  , _finished(other._finished)
  , _prompt_tokens(std::move(other._prompt_tokens))
  , _stops(std::move(other._stops))
  , _last_error(std::move(other._last_error)) {
  other._bpe_loaded = false;
  other._gen_active = false;
  other._prompt_sent = false;
  other._finished = false;
}
StrataEngine::~StrataEngine() {
  if (_pipe.alive()) {
    _pipe.write_line("QUIT");
    _pipe.kill(2000);
  }
}
// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------
bool StrataEngine::load_model(const ModelLoad &load) {
  set_error("");
  // Load the Strata run config (JSON) from the model path.
  {
    std::string err;
    if (!strata_config_load(load.model_path, _config, err)) {
      set_error("config load failed: " + err);
      return false;
    }
  }
  // Log config summary before building command
  log_write(LEVEL_INFO, "strata",
            "config: exe=%s mtp=[%s] spec=%d parallel=%d",
            _config.exe_path.c_str(), _config.mtp_path.c_str(),
            _config.spec, _config.parallel);
  // Build the command line from the run config.
  // Format: <exe> --serve <args> [--mtp <path>] [--spec N] [--parallel N]
  std::string cmd = _config.exe_path + " --serve";
  if (!_config.args.empty()) {
    cmd += " " + _config.args;
  }
  // Auto-detect MTP file if not specified in config.
  // Looks for *-MTP.strata in the same directory as the --model arg.
  {
    std::string mtp = _config.mtp_path;
    if (mtp.empty()) {
      // Extract model path from args: find "--model <path>"
      const std::string marker = "--model ";
      size_t pos = _config.args.find(marker);
      if (pos != std::string::npos) {
        size_t start = pos + marker.size();
        size_t end = _config.args.find(' ', start);
        if (end == std::string::npos) { end = _config.args.size(); }
        std::string model_path = _config.args.substr(start, end - start);
        namespace fs = std::filesystem;
        fs::path model_dir = fs::path(model_path).parent_path();
        log_write(LEVEL_INFO, "strata",
                  "MTP auto-detect: scanning %s", model_dir.c_str());
        if (fs::exists(model_dir)) {
          for (const auto &entry : fs::directory_iterator(model_dir)) {
            std::string name = entry.path().filename().string();
            if (name.size() > 9 && name.substr(name.size() - 9) == "-MTP.strata") {
              mtp = entry.path().string();
              break;
            }
          }
        } else {
          log_write(LEVEL_WARNING, "strata",
                    "MTP auto-detect: model dir does not exist: %s",
                    model_dir.c_str());
        }
      } else {
        log_write(LEVEL_WARNING, "strata",
                  "MTP auto-detect: no --model arg found in config.args");
      }
    }
    if (!mtp.empty()) {
      cmd += " --mtp " + mtp;
      log_write(LEVEL_INFO, "strata", "MTP: %s", mtp.c_str());
    } else {
      log_write(LEVEL_WARNING, "strata",
                "MTP: no MTP file found (config empty, auto-detect failed)");
    }
  }
  if (_config.spec > 0) {
    cmd += " --spec " + std::to_string(_config.spec);
  }
  if (_config.parallel > 0) {
    cmd += " --parallel " + std::to_string(_config.parallel);
  }
  log_write(LEVEL_INFO, "strata", "spawning: %s", cmd.c_str());
  if (!_pipe.spawn(cmd)) {
    set_error("spawn failed: " + _pipe.error());
    return false;
  }
  log_write(LEVEL_INFO, "strata", "spawned pid=%d", (int)_pipe.pid());
  // Drain any stderr output from the child (startup diagnostics)
  {
    std::string chunk;
    int stderr_lines = 0;
    while (_pipe.drain_stderr(chunk)) {
      drain_and_log_stderr_chunk(chunk);
      stderr_lines++;
    }
    log_write(LEVEL_INFO, "strata", "pre-read stderr drain: %d chunks", stderr_lines);
  }
  // Read INFO line from child (key=value format)
  log_write(LEVEL_INFO, "strata", "waiting for INFO line (timeout=300000ms)...");
  std::string line;
  if (!_pipe.read_line_with_progress(line, 300000, [this](const std::string &chunk) {
    drain_and_log_stderr_chunk(chunk);
    if (_progress_cb) { _progress_cb(chunk); }
  })) {
    std::string detail;
    if (_pipe.alive()) {
      detail = " (child still running — likely GPU memory pressure)";
    } else {
      detail = " (child exited, code=" + std::to_string(_pipe.exit_code()) + ")";
    }
    log_write(LEVEL_ERROR, "strata", "TIMEOUT waiting for INFO. partial stdout=[%s]", line.c_str());
    set_error("timeout waiting for INFO: " + _pipe.error() + detail);
    drain_and_log_stderr();
    _pipe.kill();
    return false;
  }
  log_write(LEVEL_INFO, "strata", "received INFO line: [%s]", line.c_str());
  if (!parse_info_line(line)) {
    set_error("failed to parse INFO line: " + line);
    _pipe.kill();
    return false;
  }
  // Wait for READY (format: READY <ctx> [stop] [hold])
  log_write(LEVEL_INFO, "strata", "waiting for READY line (timeout=300000ms)...");
  if (!_pipe.read_line_with_progress(line, 300000, [this](const std::string &chunk) {
    drain_and_log_stderr_chunk(chunk);
    if (_progress_cb) { _progress_cb(chunk); }
  })) {
    std::string detail;
    if (_pipe.alive()) {
      detail = " (child still running)";
    } else {
      detail = " (child exited, code=" + std::to_string(_pipe.exit_code()) + ")";
    }
    log_write(LEVEL_ERROR, "strata", "TIMEOUT waiting for READY. partial stdout=[%s]", line.c_str());
    set_error("timeout waiting for READY: " + _pipe.error() + detail);
    drain_and_log_stderr();
    _pipe.kill();
    return false;
  }
  log_write(LEVEL_INFO, "strata", "received READY line: [%s]", line.c_str());
  if (!parse_ready_line(line)) {
    set_error("failed to parse READY line: " + line);
    _pipe.kill();
    return false;
  }
  // Load BPE tokenizer from the config tokenizer directory
  _bpe = std::make_unique<StrataBpe>();
  std::string bpe_err;
  if (!_bpe->load(_config.tokenizer_path, bpe_err)) {
    set_error("tokenizer load failed: " + bpe_err);
    _pipe.kill();
    return false;
  }
  _bpe_loaded = true;
  _tokens_generated = 0;
  _gen_active = false;
  _prompt_sent = false;
  _finished = false;
  _prompt_tokens.clear();
  return true;
}
void StrataEngine::reset() {
  if (_gen_active) {
    _pipe.write_line("STOP");
    _gen_active = false;
  }
  _prompt_sent = false;
  _finished = false;
  _tokens_generated = 0;
  _prompt_tokens.clear();
}
const char *StrataEngine::last_error() const {
  return _last_error.c_str();
}
// ---------------------------------------------------------------------------
// Configuration
// ---------------------------------------------------------------------------
void StrataEngine::add_stop(const char *stop) {
  _stops.push_back(stop);
}
void StrataEngine::set_max_tokens(int n) { _max_tokens = n; }
void StrataEngine::set_temperature(float v) { _sampling.temperature = v; }
void StrataEngine::set_top_k(int v) { _sampling.top_k = v; }
void StrataEngine::set_top_p(float v) { _sampling.top_p = v; }
void StrataEngine::set_min_p(float v) { _sampling.min_p = v; }
void StrataEngine::set_penalty_repeat(float v) { _sampling.penalty_repeat = v; }
void StrataEngine::set_penalty_freq(float v) { _sampling.penalty_freq = v; }
void StrataEngine::set_penalty_present(float v) { _sampling.penalty_present = v; }
void StrataEngine::set_penalty_last_n(int32_t v) { _sampling.penalty_last_n = v; }
void StrataEngine::set_seed(unsigned int v) { _sampling.seed = v; }
void StrataEngine::set_log_level(int) { /* child manages its own logging */ }
// ---------------------------------------------------------------------------
// Generation
// ---------------------------------------------------------------------------
bool StrataEngine::add_message(ModelIter &iter, const string &role,
                               const string &content) {
  if (!_bpe_loaded) {
    set_error("tokenizer not loaded");
    return false;
  }
  // Tokenize the content
  std::vector<int32_t> tokens = tokenize(content);
  _prompt_tokens.insert(_prompt_tokens.end(), tokens.begin(), tokens.end());
  // Track tokens in the iter
  iter._tokens_generated = 0;
  iter._has_next = true;
  return true;
}
string StrataEngine::next(ModelIter &iter) {
  if (_finished) {
    iter._has_next = false;
    return "";
  }
  // First call: send GEN with buffered prompt tokens
  if (!_prompt_sent) {
    if (!send_gen()) {
      iter._has_next = false;
      return "";
    }
    _prompt_sent = true;
    _gen_active = true;
  }
  // Read tokens until DONE
  std::string token_text;
  if (!read_until_done(token_text)) {
    _gen_active = false;
    _finished = true;
    iter._has_next = false;
    return "";
  }
  _tokens_generated++;
  iter._tokens_generated = _tokens_generated;
  iter._last_word = token_text;
  // Check stop sequences
  for (const auto &stop : _stops) {
    if (!token_text.empty() &&
        token_text.size() >= stop.size() &&
        token_text.compare(token_text.size() - stop.size(),
                          stop.size(), stop) == 0) {
      _finished = true;
      _gen_active = false;
      iter._has_next = false;
      return token_text;
    }
  }
  // Check max tokens
  if (_tokens_generated >= _max_tokens) {
    _finished = true;
    _gen_active = false;
    iter._has_next = false;
  }
  return token_text;
}
// ---------------------------------------------------------------------------
// Memory
// ---------------------------------------------------------------------------
ModelMemoryInfo StrataEngine::memory_info() const {
  ModelMemoryInfo mi = {};
  mi.model_native_max_ctx = _info.n_ctx;
  return mi;
}
float StrataEngine::memory_kv_percent() const {
  // Strata child process manages its own KV cache.
  // We'd need an extension to the protocol to query this.
  // Return 0 for now.
  return 0.0f;
}
bool StrataEngine::is_memory_flush() const {
  return false;
}
// ---------------------------------------------------------------------------
// Private helpers
// ---------------------------------------------------------------------------
void StrataEngine::set_error(const std::string &msg) {
  _last_error = msg;
}
void StrataEngine::drain_and_log_stderr() {
  std::string chunk;
  while (_pipe.drain_stderr(chunk)) {
    drain_and_log_stderr_chunk(chunk);
  }
}
void StrataEngine::drain_and_log_stderr_chunk(const std::string &chunk) {
  // Split into lines and log each
  size_t start = 0;
  while (start < chunk.size()) {
    size_t nl = chunk.find('\n', start);
    if (nl == std::string::npos) { nl = chunk.size(); }
    std::string line = chunk.substr(start, nl - start);
    if (!line.empty()) {
      log_write(LEVEL_INFO, "strata", "%s", line.c_str());
    }
    start = nl + 1;
  }
}
std::vector<int32_t> StrataEngine::tokenize(const std::string &text) const {
  if (!_bpe_loaded || !_bpe) { return {}; }
  return _bpe->encode(text);
}
std::string StrataEngine::decode_token(int32_t id) const {
  if (!_bpe_loaded || !_bpe) { return ""; }
  return _bpe->decode_token(id);
}
std::string StrataEngine::build_gen_line() const {
  std::ostringstream oss;
  oss << "GEN " << _max_tokens;
  // Sampling params (q4s format: only non-default values)
  if (_sampling.temperature != 1.0f) {
    oss << " temperature=" << _sampling.temperature;
  }
  if (_sampling.top_p != 0.95f) {
    oss << " top_p=" << _sampling.top_p;
  }
  int top_k = _sampling.top_k;
  if (top_k > 64) { top_k = 64; }
  if (top_k != 20) {
    oss << " top_k=" << top_k;
  }
  if (_sampling.min_p != 0.0f) {
    oss << " min_p=" << _sampling.min_p;
  }
  // Penalties
  bool any_penalty = false;
  if (_sampling.penalty_repeat != 1.0f) {
    oss << " penalty_repeat=" << _sampling.penalty_repeat;
    any_penalty = true;
  }
  if (_sampling.penalty_freq != 0.0f) {
    oss << " penalty_freq=" << _sampling.penalty_freq;
    any_penalty = true;
  }
  if (_sampling.penalty_present != 0.0f) {
    oss << " penalty_present=" << _sampling.penalty_present;
    any_penalty = true;
  }
  if (any_penalty) {
    int pln = _sampling.penalty_last_n;
    if (pln <= 0) { pln = 64; }
    oss << " penalty_last_n=" << pln;
  }
  if (_sampling.seed != 0) {
    oss << " seed=" << _sampling.seed;
  }
  // Token IDs (space-separated from params)
  oss << " ";
  for (size_t i = 0; i < _prompt_tokens.size(); ++i) {
    if (i > 0) { oss << ","; }
    oss << _prompt_tokens[i];
  }
  return oss.str();
}
bool StrataEngine::send_gen() {
  if (_prompt_tokens.empty()) {
    set_error("no tokens to generate from");
    log_write(LEVEL_ERROR, "strata", "send_gen: no prompt tokens");
    return false;
  }
  // Diagnostics: log token ID range and count
  {
    int32_t min_id = _prompt_tokens[0], max_id = _prompt_tokens[0];
    for (auto id : _prompt_tokens) {
      if (id < min_id) { min_id = id; }
      if (id > max_id) { max_id = id; }
    }
    // First 5 and last 5 IDs
    std::string first_ids, last_ids;
    for (size_t i = 0; i < _prompt_tokens.size() && i < 5; ++i) {
      if (i > 0) { first_ids += ","; }
      first_ids += std::to_string(_prompt_tokens[i]);
    }
    size_t start = (_prompt_tokens.size() > 5) ? (_prompt_tokens.size() - 5) : 0;
    for (size_t i = start; i < _prompt_tokens.size(); ++i) {
      if (i > start) { last_ids += ","; }
      last_ids += std::to_string(_prompt_tokens[i]);
    }
    log_write(LEVEL_INFO, "strata",
              "send_gen: %zu tokens, min_id=%d max_id=%d first=[%s] last=[%s]",
              _prompt_tokens.size(), min_id, max_id, first_ids.c_str(),
              last_ids.c_str());
  }
  std::string line = build_gen_line();
  log_write(LEVEL_INFO, "strata", "send_gen: line=%zu bytes, head=[%.200s]",
            line.size(), line.c_str());
  if (line.size() > 100) {
    log_write(LEVEL_INFO, "strata", "send_gen: tail=[%.100s]",
              line.c_str() + line.size() - 100);
  }
  if (!_pipe.write_line(line)) {
    set_error("write GEN failed: " + _pipe.error());
    log_write(LEVEL_ERROR, "strata", "send_gen: write failed: %s", _pipe.error().c_str());
    return false;
  }
  // PP, RESUME, REUSED lines arrive before the first T —
  // read_until_done() handles them.
  return true;
}
bool StrataEngine::read_until_done(std::string &token_text) {
  token_text.clear();
  int lines_read = 0;
  while (true) {
    drain_and_log_stderr();
    std::string line;
    if (!_pipe.read_line(line, 300000)) {
      set_error("timeout or EOF reading token: " + _pipe.error());
      log_write(LEVEL_ERROR, "strata", "read_until_done: failed after %d lines: %s",
                lines_read, _pipe.error().c_str());
      _gen_active = false;
      _finished = true;
      return false;
    }
    ++lines_read;
    if (line.size() >= 2 && line.substr(0, 2) == "T ") {
      int32_t id = std::atoi(line.c_str() + 2);
      token_text = decode_token(id);
      return true;
    }
    if (line.size() >= 5 && line.substr(0, 5) == "DONE ") {
      log_write(LEVEL_DEBUG, "strata", "read_until_done: DONE after %d lines: %s",
                lines_read, line.c_str());
      _gen_active = false;
      _finished = true;
      parse_done_line(line);
      return false;
    }
    if (line.size() >= 3 && line.substr(0, 3) == "PP ") {
      // PP <position> <prompt_tokens> <ms> <tok/s> — per-chunk progress, skip
      continue;
    }
    if (line.size() >= 7 && line.substr(0, 7) == "RESUME ") {
      // RESUME <n> — n prompt tokens not re-read, skip
      continue;
    }
    if (line.size() >= 7 && line.substr(0, 7) == "REUSED ") {
      // REUSED <n> — prompt tokens reused from cache, skip
      continue;
    }
    if (line.size() >= 4 && line.substr(0, 4) == "ERR ") {
      set_error("engine error: " + line.substr(4));
      log_write(LEVEL_ERROR, "strata", "read_until_done: ERR after %d lines: %s",
                lines_read, line.c_str());
      _gen_active = false;
      _finished = true;
      return false;
    }
    log_write(LEVEL_DEBUG, "strata", "read_until_done: unknown line #%d: %s",
              lines_read, line.c_str());
  }
}
bool StrataEngine::parse_info_line(const std::string &line) {
  // INFO key=value key=value ...
  // e.g. "INFO logit_bias=1 context=131072 kv=int8 ... engine=0.1.77"
  if (line.substr(0, 5) != "INFO ") {
    return false;
  }
  std::string payload = line.substr(5);
  std::istringstream iss(payload);
  std::string token;
  while (iss >> token) {
    size_t eq = token.find('=');
    if (eq == std::string::npos) {
      continue;
    }
    std::string key   = token.substr(0, eq);
    std::string value = token.substr(eq + 1);
    if (key == "context") {
      _info.n_ctx = std::atoi(value.c_str());
    } else if (key == "kv") {
      _info.kv_type = value;
    } else if (key == "engine") {
      _info.engine_version = value;
    }
  }
  return true;
}
bool StrataEngine::parse_ready_line(const std::string &line) {
  // READY <ctx> [stop] [hold] [holdb]
  // e.g. "READY 131072 stop hold holdb"
  if (line.substr(0, 5) != "READY") {
    return false;
  }
  std::istringstream iss(line);
  std::string tag;
  int ctx;
  iss >> tag >> ctx;
  _info.n_ctx = ctx;
  std::string cap;
  while (iss >> cap) {
    if (cap == "stop")  { _info.cap_stop  = true; }
    if (cap == "hold")  { _info.cap_hold  = true; }
    if (cap == "holdb") { _info.cap_holdb = true; }
  }
  return true;
}
bool StrataEngine::parse_done_line(const std::string &line) {
  // DONE <stats> — e.g. "DONE tokens=128 tps=45.2"
  // Parse stats for future use (timing, throughput)
  // For now, just acknowledge
  (void)line;
  return true;
}