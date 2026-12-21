// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

// engine.h - abstract inference engine interface (dependency inversion)
//
// agent.cpp depends on Engine, not on Llama directly.
// Each backend (llama.cpp) provides a concrete implementation.

#ifndef ENGINE_H
#define ENGINE_H

#include <chrono>
#include <cstring>
#include <string>
#include <vector>

#include "rag.h"

using namespace std;

// ---------------------------------------------------------------------------
// Shared types
// ---------------------------------------------------------------------------

enum class KVCachePreset {
  F16,       // max quality, most VRAM
  Balanced,  // good middle ground
  Compact,   // max memory savings
};

struct ModelMemoryInfo {
  // KV cache / expert cache
  int     kv_used;
  int     kv_total;
  float   kv_percent;

  // GPU VRAM
  size_t  vram_used;
  size_t  vram_total;
  float   vram_percent;

  // Model layers (llama.cpp only)
  int     n_layers_total;
  int     n_layers_gpu;
  int     n_layers_cpu;
  int     model_native_max_ctx;

  // Advice string for the UI
  string  advice;
};

struct ModelLoad {
  string model_path;
  int n_ctx;
  int n_batch;
  int n_ubatch;
  int n_gpu_layers;
  int log_level;
  bool offload_kqv;
  int n_threads;
  int n_threads_batch;
  int   rope_scaling_type = 0;   // 0 = unspecified
  float rope_freq_scale = 0.0f;
  KVCachePreset kv_cache_preset;
  int   load_mode = -1;          // -1=AUTO, 0=NONE, 1=MMAP, 2=MLOCK, 3=MMAP_MLOCK, 4=DIRECT_IO
  int   lazy_mode = 1;           // 0=OFF, 1=AUTO, 2=ON
  int   n_cpu_moe = 0;           // number of MoE layers to run on CPU (0=auto)
  size_t moe_cache_size = 0;     // device cache bytes for MoE experts, 0=disabled
  float  moe_cache_cpu_share = 0.0f; // share of misses on CPU, 0..1
  bool mtp_enabled = true;
  int  mtp_n_max = 3;
  int  mtp_n_min = 0;
  float mtp_p_min = 0.0f;
  float mtp_pos_threshold = 0.30f;
  bool mtp_adaptive = true;
  bool suffix_enabled = false;
  int  suffix_ngram = 4;
  int  suffix_max_draft = 2;
  bool ngram_spec_enabled = false;
  int  ngram_spec_n = 12;
  int  ngram_spec_m = 48;
  int  ngram_spec_min_hits = 1;
};
struct GgufTensorInfo {
  string name;
  size_t size;
};

// ---------------------------------------------------------------------------
// Forward declarations
// ---------------------------------------------------------------------------

struct ModelIter;

// ---------------------------------------------------------------------------
// Engine - abstract interface
// ---------------------------------------------------------------------------

struct Engine {
  virtual ~Engine() = default;

  // --- lifecycle -----------------------------------------------------------
  virtual bool load_model(const ModelLoad &load) = 0;
  virtual void reset() = 0;
  virtual const char *last_error() const = 0;

  // --- configuration -------------------------------------------------------
  virtual void add_stop(const char *stop) = 0;
  virtual void set_max_tokens(int n) = 0;
  virtual void set_temperature(float v) = 0;
  virtual void set_top_k(int v) = 0;
  virtual void set_top_p(float v) = 0;
  virtual void set_min_p(float v) = 0;
  virtual void set_penalty_repeat(float v) = 0;
  virtual void set_penalty_freq(float v) = 0;
  virtual void set_penalty_present(float v) = 0;
  virtual void set_penalty_last_n(int32_t v) = 0;
  virtual void set_seed(unsigned int v) = 0;
  virtual void set_log_level(int level) = 0;

  // --- generation ----------------------------------------------------------
  virtual bool add_message(ModelIter &iter, const string &role,
                           const string &content) = 0;
  virtual string next(ModelIter &iter) = 0;

  // --- memory --------------------------------------------------------------
  virtual ModelMemoryInfo memory_info() const = 0;
  virtual float memory_kv_percent() const = 0;
  virtual bool is_memory_flush() const = 0;

  // --- model info ----------------------------------------------------------
  virtual bool is_gemma_4() const { return false; }
  virtual bool is_can_shift() const { return false; }
  // --- GGUF inspection (no gguf.h types leak) -------------------------------
  virtual vector<GgufTensorInfo> get_gguf_tensors(const string &) const { return {}; }

  // --- MTP best-settings (for persistence on exit) -------------------------
  virtual bool  mtp_has_best() const { return false; }
  virtual int   mtp_best_n_max() const { return 0; }
  virtual int   mtp_best_n_min() const { return 0; }
  virtual float mtp_best_p_min() const { return 0.0f; }
  virtual float mtp_best_pos_threshold() const { return 0.0f; }

  // --- capabilities (agent.cpp gates features on these) ---------------------
  virtual bool supports_rag() const { return false; }
  virtual bool supports_mtp_tuning() const { return false; }
  virtual bool supports_kv_control() const { return false; }

  // --- RAG / embedding (no-op defaults) ---------
  virtual bool load_embedding_model(const string &) { return false; }
  virtual int  get_embed_dim() const { return 0; }
  virtual bool embed_text(const string &, vector<float> &, int) { return false; }
  virtual string rag_retrieve(const RagDB &, const string &,
                              int, RagSession &) { return ""; }
  virtual string rag_retrieve_multi(RagLibrary &, const string &,
                                    int, int) { return ""; }
  virtual bool rag_index(RagDB &, const string &) { return false; }
  virtual bool rag_index_prose(RagDB &, const string &,
                               const string &) { return false; }
};

// ---------------------------------------------------------------------------
// ModelIter - per-generation iteration state (engine-agnostic)
// ---------------------------------------------------------------------------

struct ModelIter {
  explicit ModelIter();
  ~ModelIter() = default;

  ModelIter(ModelIter &&other) noexcept;
  ModelIter(const ModelIter &) = delete;
  ModelIter &operator=(const ModelIter &) = delete;

  Engine *_engine;
  string _last_word;
  string _tail;
  chrono::high_resolution_clock::time_point _t_start;
  int _repetition_count;
  int _tokens_generated;
  bool _has_next;
  bool _ignore_stop;
};

// ---------------------------------------------------------------------------
// Global engine callbacks
// ---------------------------------------------------------------------------

// Set a global abort callback. Called by the backend when a fatal
// engine-level error occurs (e.g. OOM in ggml). Each backend
// (llama) provides its own implementation.
void engine_set_abort_callback(void (*cb)(const char *msg));
// Install the process-wide ggml/llama log capture. Call this before anything can
// register a backend (engine_detect_vram(), model load): with no callback ggml
// writes device chatter straight to stderr, over whatever the UI is drawing.
// Idempotent; the engine implementation layers its own callback on top.
void engine_init_logging();
// Read GGUF tensor metadata from a file (no Engine instance required).
// Returns an empty vector on failure.
vector<GgufTensorInfo> engine_get_gguf_tensors(const string &path);
// Detect total GPU VRAM in bytes (0 if no GPU). Safe to call before model load.
uint64_t engine_detect_vram();

#endif // ENGINE_H
