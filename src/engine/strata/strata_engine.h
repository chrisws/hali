// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// strata_engine.h - Strata pipe-based engine backend
//
// Spawns a Strata inference binary (strata-q4-lite, etc.) as a
// child process and communicates via a line protocol over
// stdin/stdout.
//
// Protocol (verified against strata-q4-lite 0.1.77 source):
//   child → INFO key=value ...             model metadata (context, kv, engine, ...)
//   child → READY <ctx> stop hold holdb    model loaded, ready
//   us    → GEN <max> [key=val ...] <id,id,...>
//   child → PP <pos> <toks> <ms> <tok/s>   per-chunk prompt progress
//   child → RESUME <n>                     n prompt tokens not re-read
//   child → REUSED <n>                     n prompt tokens from cache
//   child → T <id>                         per-token output
//   child → DONE <gen> <ptoks> <pms> <dms> <reason> ...
//   child → ERR <message>                  request failed
//   us    → STOP                           abort current generation
//   us    → QUIT                           shut down
//
// Tokenization is done on the Hali side via StrataBpe;
// the child process handles inference only.
#ifndef STRATA_ENGINE_H
#define STRATA_ENGINE_H
#include "engine.h"
#include "strata_pipe.h"
#include "strata_config.h"
#include "strata_bpe.h"
#include <memory>
#include <string>
#include <vector>
// ---------------------------------------------------------------------------
// StrataEngine - pipe-based Engine implementation for Strata
// ---------------------------------------------------------------------------
struct StrataEngine : public Engine {
  StrataEngine();
  ~StrataEngine() override;
  // non-copyable, movable
  StrataEngine(const StrataEngine &) = delete;
  StrataEngine &operator=(const StrataEngine &) = delete;
  StrataEngine(StrataEngine &&other) noexcept;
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
  // --- progress callback (called with stderr lines during model load) ------
  void set_progress_callback(std::function<void(const std::string &)> cb) override {
    _progress_cb = std::move(cb);
  }
private:
  // --- child process -------------------------------------------------------
  StrataPipe _pipe;
  // --- run config ----------------------------------------------------------
  StrataConfig _config;
  // --- tokenizer (Hali-side BPE) -------------------------------------------
  std::unique_ptr<StrataBpe> _bpe;
  bool _bpe_loaded = false;
  // --- model metadata (from INFO line) -------------------------------------
  struct ModelInfo {
    int         n_ctx   = 0;
    std::string kv_type;
    std::string engine_version;
    // capabilities from READY line
    bool cap_stop  = false;
    bool cap_hold  = false;
    bool cap_holdb = false;
  };
  ModelInfo _info;
  // --- sampling parameters (sent with GEN) ---------------------------------
  struct Sampling {
    float temperature = 1.0f;
    int   top_k       = 20;
    float top_p       = 0.95f;
    float min_p       = 0.0f;
    float penalty_repeat  = 1.0f;
    float penalty_freq    = 0.0f;
    float penalty_present = 0.0f;
    int   penalty_last_n  = 0;
    unsigned int seed      = 0;
  };
  Sampling _sampling;
  // --- generation state ----------------------------------------------------
  int  _max_tokens      = 512;
  int  _tokens_generated = 0;
  bool _gen_active      = false;   // GEN sent, awaiting T/DONE
  bool _prompt_sent     = false;   // tokens buffered, GEN not yet sent
  bool _finished        = false;   // DONE received
  // token buffer (accumulated from add_message, sent on first next())
  std::vector<int32_t> _prompt_tokens;
  // --- stop sequences ------------------------------------------------------
  std::vector<std::string> _stops;
  // --- error tracking ------------------------------------------------------
  std::string _last_error;
  // --- progress callback ---------------------------------------------------
  std::function<void(const std::string &)> _progress_cb;
  // --- helpers -------------------------------------------------------------
  void set_error(const std::string &msg);
  void drain_and_log_stderr();
  void drain_and_log_stderr_chunk(const std::string &chunk);
  bool send_gen();
  bool read_until_done(std::string &token_text);
  std::vector<int32_t> tokenize(const std::string &text) const;
  std::string decode_token(int32_t id) const;
  std::string build_gen_line() const;
  bool parse_info_line(const std::string &line);
  bool parse_ready_line(const std::string &line);
  bool parse_done_line(const std::string &line);
};
#endif // STRATA_ENGINE_H