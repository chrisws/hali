// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include <format>
#include <cmath>
#include <utility>
#include <cstddef>
#include <vector>
#include <chrono>
#include <algorithm>
#include <sstream>

#include "ggml-cuda.h"
#include "ggml-backend.h"
#include "gguf.h"
#include "llama.h"
#include "log.h"
#include "chat.h"

#include "llama_sb.h"
#include "logging.h"
#include "string_utils.h"
#include "gpu_info.h"
#include "moe_layout.h"

constexpr int MAX_REPEAT = 50;

//
// Global abort callback (engine.h interface)
//
void engine_set_abort_callback(void (*cb)(const char *msg)) {
  ggml_set_abort_callback(cb);
}
//
// Process-wide capture of ggml/llama log output.
//
// Registering a backend (ggml_backend_load_all(), llama_backend_init()) makes
// ggml emit device chatter through its logger. Until a callback is installed the
// default writes it straight to stderr, which tears the notcurses display. This
// capture is installed once at startup, before any engine exists, so the first
// backend probe stays silent even when no Llama has been built yet. It holds no
// engine pointer, so it remains valid after the engine is destroyed.
//
static void engine_log_capture(enum ggml_log_level level, const char *text,
                               void *user_data) {
  (void)user_data;
  if (level != GGML_LOG_LEVEL_ERROR) {
    return;  // info/debug chatter is neither shown nor logged
  }
  const std::string msg = text ? utils::trim(text) : std::string();
  log_write(LEVEL_ERROR, "llama", "LLAMA: %s", msg.c_str());
}

//
// Install the log capture that is active before any Llama exists. Idempotent;
// the Llama constructor layers its own callback on top of it and the destructor
// hands control back here so no callback outlives its engine.
//
void engine_init_logging() {
  llama_log_set(engine_log_capture, nullptr);
  const std::string path = std::string(".hali/hali-common.log");
  common_log_set_file(common_log_main(), path.c_str());
  common_log_set_verbosity_thold(0);
}

static bool read_vram(size_t &used, size_t &total) {
  size_t free = 0;
  total = 0;
#ifdef GGML_USE_CUDA
  ggml_backend_cuda_get_device_memory(0, &free, &total);
  if (total > 0) {
    used = total - free;
    return true;
  }
#endif
  return false;
}

static uint64_t vram_bytes() {
  ggml_backend_dev_t dev = ggml_backend_dev_by_type(GGML_BACKEND_DEVICE_TYPE_GPU);
  if (!dev) {
    return 0;
  }
  size_t free_bytes = 0;
  size_t total_bytes = 0;
  ggml_backend_dev_memory(dev, &free_bytes, &total_bytes);
  return static_cast<uint64_t>(total_bytes);
}

Llama::Llama() :
  _model(nullptr),
  _ctx(nullptr),
  _sampler(nullptr),
  _vocab(nullptr),
  _penalty_last_n(0),
  _penalty_repeat(0),
  _penalty_freq(0.0f),
  _penalty_present(0.0f),
  _temperature(0),
  _top_p(0),
  _min_p(0),
  _top_k(0),
  _max_tokens(0),
  _log_level(GGML_LOG_LEVEL_CONT),
  _n_gpu_layers(0),
  _n_system_tokens(0),
  _tokens_physically_used(0),
  _is_gemma4(false),
  _is_muse(false),
  _sampler_dirty(false),
  _can_shift(false),
  _memory_flush(false),
  _seed(LLAMA_DEFAULT_SEED),
  _tmpls(nullptr) {
  // Capture library logging before the backend registry is built: the first
  // ggml_backend_load_all() would otherwise print device info to stderr, over
  // whatever the UI happens to be drawing.
  engine_init_logging();
  llama_log_set([](enum ggml_log_level level, const char *text, void *user_data) {
    Llama *llama = static_cast<Llama *>(user_data);
    if (level == GGML_LOG_LEVEL_ERROR && llama->_last_error.empty()) {
      // remember the first error message
      llama->_last_error = text;
    }
    // always log errors; log others if above threshold
    if (level == GGML_LOG_LEVEL_ERROR || level > llama->_log_level) {
      log_write(LEVEL_INFO, "llama", "LLAMA: %s", utils::trim(text).c_str());
    }
  }, this);

  // The common-module logger is installed by engine_init_logging() above.

  reset();
  llama_backend_init();
}

Llama::Llama(Llama &&other) noexcept
  : _model(std::exchange(other._model, nullptr))
  , _ctx(std::exchange(other._ctx, nullptr))
  , _sampler(std::exchange(other._sampler, nullptr))
  , _vocab(std::exchange(other._vocab, nullptr))
  , _stop_sequences(std::move(other._stop_sequences))
  , _last_error(std::move(other._last_error))
  , _template(std::move(other._template))
  , _penalty_last_n(other._penalty_last_n)
  , _penalty_repeat(other._penalty_repeat)
  , _penalty_freq(other._penalty_freq)
  , _penalty_present(other._penalty_present)
  , _temperature(other._temperature)
  , _top_p(other._top_p)
  , _min_p(other._min_p)
  , _top_k(other._top_k)
  , _max_tokens(other._max_tokens)
  , _log_level(other._log_level)
  , _n_gpu_layers(other._n_gpu_layers)
  , _n_system_tokens(other._n_system_tokens)
  , _tokens_physically_used(other._tokens_physically_used)
  , _is_gemma4(other._is_gemma4)
  , _is_muse(other._is_muse)
  , _sampler_dirty(other._sampler_dirty)
  , _can_shift(other._can_shift)
  , _memory_flush(other._memory_flush)
  , _seed(other._seed)
  , _tmpls(std::exchange(other._tmpls, nullptr))
  , _history(std::move(other._history))
  , _muse_state(other._muse_state)
  , _muse_recipient(std::move(other._muse_recipient))
  , _muse_header_buf(std::move(other._muse_header_buf))
  , _mtp(std::move(other._mtp)) {
}

Llama::~Llama() {
  if (_mtp.smpl) {
    common_sampler_free(_mtp.smpl);
  }
  _mtp.spec.reset();
  _mtp.spec_init.reset();
  if (_sampler) {
    llama_sampler_free(_sampler);
  }
  if (_tmpls) {
    common_chat_templates_free(_tmpls);
    _tmpls = nullptr;
  }
  if (_ctx) {
    llama_free(_ctx);
  }
  if (_model) {
    llama_model_free(_model);
  }
  // Hand logging back to the engine-free capture: the callback installed by the
  // constructor points at this instance, and ggml can still log after it dies.
  llama_log_set(engine_log_capture, nullptr);
  llama_backend_free();
}

void Llama::reset() {
  _stop_sequences.clear();
  _history.clear();
  _last_error.clear();
  _penalty_last_n = 64;
  _penalty_repeat = 1.1f;
  _penalty_freq = 0.0f;
  _penalty_present = 0.0f;
  _temperature = 0;
  _top_k = 0;
  _top_p = 1.0f;
  _min_p = 0.0f;
  _max_tokens = 150;
  _n_system_tokens = 0;
  _tokens_physically_used = 0;
  _seed = LLAMA_DEFAULT_SEED;
  _sampler_dirty = true;
  _mtp.buf_clear();
  _mtp.has_pending = false;
  _mtp.rounds = 0;
  _mtp.drafted = 0;
  _mtp.accepted = 0;
  _muse_state = MUSE_IDLE;
  _muse_recipient.clear();
  _muse_header_buf.clear();
  if (_ctx) {
    llama_memory_clear(llama_get_memory(_ctx), true);
  }
  mtp_reset_state();
}

bool Llama::is_memory_flush() const {
  auto result = _memory_flush;
  if (result) {
    _memory_flush = false;
  }
  return result;
}

bool Llama::load_model(const LlamaLoad &load) {
  ggml_backend_load_all();

  // free any previously loaded model to avoid leaks on reload
  if (_mtp.smpl) {
    common_sampler_free(_mtp.smpl);
    _mtp.smpl = nullptr;
  }
  _mtp.spec.reset();
  _mtp.spec_init.reset();
  if (_sampler) {
    llama_sampler_free(_sampler);
    _sampler = nullptr;
  }
  if (_ctx) {
    llama_free(_ctx);
    _ctx = nullptr;
  }
  if (_model) {
    llama_model_free(_model);
    _model = nullptr;
  }
  _vocab = nullptr;
  _mtp.n_layers = 0;
  _mtp.enabled = false;
  _mtp.disabled_permanently = false;
  _mtp.buf_clear();
  _mtp.has_pending = false;

  llama_model_params mparams = llama_model_default_params();
  if (load.n_gpu_layers >= 0) {
    mparams.n_gpu_layers = load.n_gpu_layers;
  }
  if (load.load_mode >= 0) {
    mparams.load_mode = static_cast<llama_load_mode>(load.load_mode);
  }
  if (load.lazy_mode >= 0) {
    mparams.lazy_mode = static_cast<llama_lazy_mode>(load.lazy_mode);
  }
  if (load.mtp_enabled) {
    mparams.load_mtp = true;
  }
  if (load.n_cpu_moe > 0 || load.moe_cache_size > 0) {
    // Shared with src/core/model_tune.cpp so the tuner sizes the cache from
    // exactly the tensors the engine places in host memory.
    static std::vector<llama_model_tensor_buft_override> cpu_moe_ovr;
    cpu_moe_ovr.clear();
    cpu_moe_ovr.push_back({ moe_layout::kExpsRegex, ggml_backend_cpu_buffer_type() });
    cpu_moe_ovr.push_back({ nullptr, nullptr });
    mparams.tensor_buft_overrides = cpu_moe_ovr.data();
    if (load.n_cpu_moe > 0) {
      log_write(LEVEL_INFO, "llama", "HALI: n_cpu_moe=%d (experts on CPU)", load.n_cpu_moe);
    }
    if (load.moe_cache_size > 0) {
      log_write(LEVEL_INFO, "llama", "HALI: moe_cache=%zu MiB (experts on CPU for cache)",
                load.moe_cache_size / (1024*1024));
    }
  }

  _last_error.clear();
  _log_level = load.log_level;
  _n_gpu_layers = load.n_gpu_layers;
  _model = llama_model_load_from_file(load.model_path.c_str(), mparams);
  if (!_model) {
    set_last_error("Load model");
  } else {
    llama_context_params cparams = llama_context_default_params();
    cparams.n_ctx   = load.n_ctx;
    cparams.n_batch = load.n_batch;
    cparams.n_ubatch = (load.n_ubatch > 0) ? load.n_ubatch : load.n_batch;
    cparams.no_perf = true;
    cparams.attention_type = LLAMA_ATTENTION_TYPE_UNSPECIFIED;
    cparams.flash_attn_type = LLAMA_FLASH_ATTN_TYPE_ENABLED;
    cparams.rope_scaling_type = static_cast<llama_rope_scaling_type>(load.rope_scaling_type);
    cparams.rope_freq_scale   = load.rope_freq_scale;

    switch (load.kv_cache_preset) {
      case KVCachePreset::F16:
        log_write(LEVEL_INFO, "llama", "HALI: kv_cache_preset=f16");
        cparams.type_k = GGML_TYPE_F16;
        cparams.type_v = GGML_TYPE_F16;
        break;
      case KVCachePreset::Balanced:
        log_write(LEVEL_INFO, "llama", "HALI: kv_cache_preset=balanced");
        cparams.type_k = GGML_TYPE_Q8_0;
        cparams.type_v = GGML_TYPE_Q8_0;
        break;
      case KVCachePreset::Compact:
        log_write(LEVEL_INFO, "llama", "HALI: kv_cache_preset=compact");
        cparams.type_k = GGML_TYPE_Q4_0;
        cparams.type_v = GGML_TYPE_Q4_0;
        break;
    }

    // keep KV cache on GPU
    cparams.offload_kqv = load.offload_kqv;
    // MoE expert cache
    cparams.moe_cache_size = load.moe_cache_size;
    cparams.moe_cache_cpu_share = load.moe_cache_cpu_share;

    // use full-size SWA cache
    cparams.swa_full = true;

    if (load.n_threads > 0) {
      log_write(LEVEL_INFO, "llama", "HALI: n_threads: %d", load.n_threads);
      cparams.n_threads = load.n_threads;
    }

    if (load.n_threads_batch > 0) {
      log_write(LEVEL_INFO, "llama", "HALI: n_threads_batch: %d", load.n_threads_batch);
      cparams.n_threads_batch = load.n_threads_batch;
    }

    // enable native recurrent-state rollback for MTP (must be set before context creation)
    if (load.mtp_enabled && llama_model_n_layer_nextn(_model) > 0) {
      cparams.n_rs_seq = (uint32_t)load.mtp_n_max;
      cparams.n_outputs_max = cparams.n_outputs_max_per_seq = (uint32_t)load.mtp_n_max + 1;
    }

    _ctx = llama_init_from_model(_model, cparams);
    if (!_ctx) {
      set_last_error("Create context");
    } else {
      _vocab = llama_model_get_vocab(_model);
      _mtp.n_ctx   = llama_n_ctx(_ctx);
      _mtp.n_batch = llama_n_batch(_ctx);
      _template = llama_model_chat_template(_model, nullptr);
      _is_gemma4 = (_template.find("<|turn>model") != string::npos);
      _is_muse = (_template.find("<|start|>") != string::npos && _template.find("<|message|>") != string::npos);
      // Prefer llama.cpp's own Jinja runtime: it renders the model's real template
      // (escaping, recipients, eot/eom, generation prompt) instead of a hand-rolled
      // approximation, and works for any template the runtime supports.
      try {
        _tmpls = common_chat_templates_init(_model, "").release();
      } catch (const std::exception &e) {
        log_write(LEVEL_INFO, "llama", "HALI: jinja template init failed: %s", e.what());
        _tmpls = nullptr;
      }
      _can_shift = llama_memory_can_shift(llama_get_memory(_ctx));
      log_write(LEVEL_INFO, "llama", "HALI: can_shift=%d, is_gemma4=%d, is_muse=%d jinja=%d n_swa=%d",
                _can_shift, _is_gemma4, _is_muse, _tmpls != nullptr, llama_model_n_swa(_model));
      mtp_init(load);
    }
  }

  gpu_info::set_vram_bytes(vram_bytes());
  
  return _last_error.empty();
}

bool Llama::load_embedding_model(const string &model_path) {
  ggml_backend_load_all();

  llama_model_params mparams = llama_model_default_params();
  mparams.n_gpu_layers = 99;

  _last_error.clear();
  _model = llama_model_load_from_file(model_path.c_str(), mparams);
  if (!_model) {
    set_last_error("Load model");
  } else {
    llama_context_params cparams = llama_context_default_params();
    cparams.n_ctx        = 512;
    cparams.n_batch      = 512;
    cparams.embeddings   = true;
    cparams.pooling_type = LLAMA_POOLING_TYPE_MEAN;

    _ctx = llama_init_from_model(_model, cparams);
    if (!_ctx) {
      set_last_error("Create context");
    } else {
      _vocab = llama_model_get_vocab(_model);
    }
  }

  return _last_error.empty();
}

bool Llama::add_message(LlamaIter &iter, const string &role, const string &content) {
  llama_chat_message message = {role.c_str(), content.c_str()};
  int buf_size = 2 * (int)(role.size() + content.size() + 64);
  vector<char> buf(buf_size);
  int32_t n = 0;

  _last_error.clear();
  _mtp.buf_clear();
  _mtp.has_pending = false;
  _muse_state = MUSE_IDLE;
  _muse_recipient.clear();
  _muse_header_buf.clear();
  if (_template.empty()) {
    set_last_error("Chat template availability test");
    return false;
  }

  // Jinja path: only for gemma4 and Muse, which need the full template runtime.
  // Other models (Qwen, etc.) use llama_chat_apply_template directly.
  const bool use_jinja = (_is_gemma4 || _is_muse) && _tmpls;

  if (use_jinja) {
    // Jinja path: render the model's real template, keep only the new delta.
    string str = render_jinja_message(role, content);
    n = str.size();
    buf.assign(str.begin(), str.end());
    buf.push_back('\0');
  } else {
    bool add_ass = (role == "user" || role == "tool" || role == "tool_result");
    n = llama_chat_apply_template(_template.c_str(), &message, 1, add_ass, buf.data(), buf_size);
    if (n < 0) {
      log_write(LEVEL_INFO, "llama", "HALI: unsupported template: %s", _template.c_str());
      set_last_error("Chat template support test");
      return false;
    } else if (n > (int32_t)buf.size()) {
      buf.resize(n);
      llama_chat_apply_template(_template.c_str(), &message, 1, add_ass, buf.data(), buf.size());
    }
  }
  string prompt(buf.data(), n);

  if (_sampler_dirty) {
    // avoid wasteful rebuild
    if (!configure_sampler()) {
      return false;
    }
    _sampler_dirty = false;
  }

  vector<llama_token> prompt_tokens = tokenize(prompt);
  if (prompt_tokens.size() == 0) {
    return false;
  }

  if (role == "system") {
    // always retain system tokens
    _n_system_tokens = prompt_tokens.size();
  }

  if (!make_space_for_tokens(prompt_tokens.size())) {
    return false;
  }

  // batch decode tokens
  if (!batch_decode_tokens(prompt_tokens)) {
    return false;
  }

  // record only after the delta is committed, so a failed decode cannot leave a
  // history entry that the next delta computation would double-count
  if ((_is_gemma4 || _is_muse) && _tmpls) {
    _history.emplace_back(role, content);
  }

  // handle encoder models
  if (llama_model_has_encoder(_model)) {
    // for example: T5, BART, and mBART.
    // Used for translation, summarization, text-to-text, paraphrasing, question answering
    llama_token decoder_start_token_id = llama_model_decoder_start_token(_model);
    if (decoder_start_token_id == LLAMA_TOKEN_NULL) {
      decoder_start_token_id = llama_vocab_bos(_vocab);
    }

    auto *decoder_batch = llama_batch_ext_init(_ctx);
    int32_t d_idx = llama_batch_ext_add_token(decoder_batch, 0, decoder_start_token_id);
    llama_pos d_pos = _tokens_physically_used;
    llama_batch_ext_set_pos(decoder_batch, d_idx, &d_pos);
    llama_batch_ext_set_output_logits(decoder_batch, d_idx, true);
    if (llama_process(_ctx, LLAMA_PROCESS_TYPE_DECODE, decoder_batch)) {
      set_last_error("Failed to evaluate decoder start token");
      llama_batch_ext_free(decoder_batch);
      return false;
    }
    llama_batch_ext_free(decoder_batch);
    _tokens_physically_used += 1;
  }

  iter._tokens_generated = 0;
  iter._tail.clear();
  iter._t_start = std::chrono::high_resolution_clock::now();
  iter._engine = this;
  iter._has_next = true;
  return true;
}

string Llama::render_jinja_message(const string &role, const string &content) {
  // Render the model's real template with llama.cpp's Jinja runtime. The past
  // messages give the renderer the context it needs to place this message
  // correctly; the return value is only the new delta, which is what gets
  // appended to the KV cache.
  vector<common_chat_msg> past;
  past.reserve(_history.size());
  for (const auto &entry : _history) {
    common_chat_msg msg;
    msg.role = entry.first;
    msg.content = entry.second;
    past.push_back(std::move(msg));
  }

  common_chat_msg msg;
  msg.role = role;
  msg.content = content;

  const bool add_ass = (role == "user" || role == "tool" || role == "tool_result");
  try {
    return common_chat_format_single(_tmpls, past, msg, add_ass, true);
  } catch (const std::exception &e) {
    log_write(LEVEL_INFO, "llama", "HALI: jinja render failed for role '%s': %s",
              role.c_str(), e.what());
    set_last_error("Chat template render");
    return "";
  }
}

string Llama::parse_muse_recipient(const string &header_text) {
  return parse_muse_recipient_static(header_text);
}

string Llama::parse_muse_recipient_static(const string &header_text) {
  // Parse "to=ROLE" from Muse header text like "assistant to=self" or "assistant to=commentary"
  // Returns "self", "commentary", "user", or defaults to "user" if not found
  size_t to_pos = header_text.find("to=");
  if (to_pos == string::npos) {
    return "user";  // default to visible
  }
  size_t start = to_pos + 3;
  size_t end = header_text.find_first_of(" \t\n\r<|", start);
  if (end == string::npos) {
    end = header_text.size();
  }
  return header_text.substr(start, end - start);
}

string Llama::next(LlamaIter &iter) {
  _last_error.clear();
  if (!iter._has_next) {
    set_last_error("Iteration beyond end of stream");
    return "";
  }

  // tokens left over from the last speculative round
  if (!_mtp.buf_empty()) {
    llama_token tok = _mtp.buf_front();
    _mtp.buf_pop_front();
    return emit_token(iter, tok);
  }

  // the previous round ended with an anchor that was returned but not decoded: run the next round
  if (_mtp.has_pending) {
    _mtp.has_pending = false;
    llama_token nxt = LLAMA_TOKEN_NULL;
    if (_mtp.enabled && mtp_round(_mtp.anchor, _mtp.acc_tokens, nxt)) {
      _mtp.buf_assign(_mtp.acc_tokens.data(), (int)_mtp.acc_tokens.size());
      _mtp.buf_push_back(nxt);
      _mtp.anchor = nxt;
      _mtp.has_pending = true;
      llama_token tok = _mtp.buf_front();
      _mtp.buf_pop_front();
      return emit_token(iter, tok);
    }
    // MTP failed or got disabled: decode the anchor normally and carry on
    if (!decode_anchor(_mtp.anchor)) {
      iter._has_next = false;
      set_last_error("Failed to evaluate token during generation");
      return "";
    }
  }

  llama_token tok = sample_next();
  if (llama_vocab_is_eog(_vocab, tok)) {
    iter._has_next = false;
    return "";
  }

  if (_mtp.enabled) {
    // do NOT decode yet: the token heads the next verify batch
    _mtp.anchor = tok;
    _mtp.has_pending = true;
    return emit_token(iter, tok);
  }

  if (!decode_anchor(tok)) {
    iter._has_next = false;
    set_last_error("Failed to evaluate token during generation");
    return "";
  }
  return emit_token(iter, tok);
}

string Llama::all(LlamaIter &iter) {
  string out;
  _last_error.clear();
  while (iter._has_next) {
    string tok = next(iter);
    if (tok.empty() && !_last_error.empty()) {
      break;
    }
    out.append(tok);
  }
  return out;
}

float Llama::memory_kv_percent() const {
  llama_memory_t mem = llama_get_memory(_ctx);
  llama_pos pos_max  = llama_memory_seq_pos_max(mem, 0);
  int n_ctx          = llama_n_ctx(_ctx);
  int kv_used        = (pos_max < 0) ? 0 : (int)pos_max + 1;
  return 100.0f * kv_used / n_ctx;
}

LlamaMemoryInfo Llama::memory_info() const {
  LlamaMemoryInfo info = {};

  // KV cache usage
  llama_memory_t mem = llama_get_memory(_ctx);
  llama_pos pos_max  = llama_memory_seq_pos_max(mem, 0);
  int n_ctx          = llama_n_ctx(_ctx);
  info.kv_total      = n_ctx;
  info.kv_used       = (pos_max < 0) ? 0 : (int)pos_max + 1;
  info.kv_percent    = 100.0f * info.kv_used / info.kv_total;

  // Model layers
  // n_layer() = effective layers (excludes MTP/nextn)
  // n_layer_all = n_layer() + n_layer_nextn
  // total offloadable = n_layer_all + 1 (the +1 covers the output/embedding tensor)
  auto n_layer_eff   = llama_model_n_layer(_model);
  auto n_layer_nextn = llama_model_n_layer_nextn(_model);
  auto n_layer_all   = n_layer_eff + n_layer_nextn;
  auto n_offloadable = n_layer_all + 1;

  auto n_gpu_layers = std::max(0, _n_gpu_layers);
  info.n_layers_total = n_offloadable;
  info.n_layers_gpu   = std::min(info.n_layers_total, n_gpu_layers);
  info.n_layers_cpu   = info.n_layers_total - info.n_layers_gpu;

  // ram
  if (read_vram(info.vram_used, info.vram_total)) {
    info.vram_percent = 100.0f * info.vram_used / info.vram_total;
  }

  info.model_native_max_ctx = llama_model_n_ctx_train(_model);

  // Advice
  ostringstream advice;

  // Check structural limits & model configuration quirks
  if (info.kv_total > info.model_native_max_ctx) {
    advice << "WARNING: Configured context size (" << info.kv_total
           << ") exceeds model native training length (" << info.model_native_max_ctx
           << "). Logic flaws or repetition bugs will occur unless RoPE scaling options are enabled. ";
  }

  if (n_gpu_layers < info.n_layers_total) {
    advice << "Only " << n_gpu_layers << "/" << info.n_layers_total
           << " layers on GPU - increase n_gpu_layers if VRAM allows. ";
  } else {
    advice << "All " << info.n_layers_total << " layers on GPU. ";
  }
  if (info.n_layers_cpu > 0) {
    advice << "CPU offload active (" << info.n_layers_cpu
           << " layers on CPU) - increase n_gpu_layers if VRAM allows. ";
  }
  if (info.vram_percent > 90.0f) {
    advice << "VRAM >90% - reduce n_ctx or use Q4_0 KV cache. ";
  } else if (info.vram_percent < 60.0f && info.n_layers_cpu > 0) {
    advice << "VRAM headroom available - try adding more GPU layers. ";
  }
  if (info.kv_percent > 80.0f) {
    advice << "Context >80% full - consider calling clear_history(). ";
  }
  info.advice = advice.str();

  return info;
}

bool Llama::embed_text(const std::string &text, std::vector<float> &out, int embed_dim) {
  vector<llama_token> tokens = tokenize(text);
  if (tokens.size() == 0) {
    return false;
  }

  // truncate to context window
  int n_ctx = llama_n_ctx(_ctx);
  int n = tokens.size();
  if (n > n_ctx) {
    set_last_error(std::format("warning: chunk truncated {} -> {} tokens ", n, n_ctx));
    n = n_ctx;
    tokens.resize(n);
  }

  llama_memory_clear(llama_get_memory(_ctx), true);

  if (!batch_decode_tokens(tokens)) {
    return false;
  }

  float *emb = llama_get_embeddings_seq(_ctx, 0);
  if (!emb) {
    emb = llama_get_embeddings_ith(_ctx, n - 1);
  }

  if (!emb) {
    set_last_error("no embedding returned");
    return false;
  }

  out.assign(emb, emb + embed_dim);

  // L2 normalize
  float norm = 0.0f;
  for (float v : out) {
    norm += v * v;
  }
  norm = std::sqrt(norm);
  if (norm > 1e-9f) {
    for (float &v : out) {
      v /= norm;
    }
  }

  return true;
}

bool Llama::batch_decode_tokens(vector<llama_token> &tokens) {
  uint32_t n_batch = llama_n_batch(_ctx);
  for (size_t i = 0; i < tokens.size(); i += n_batch) {
    size_t batch_size = std::min((size_t)n_batch, tokens.size() - i);
    auto * batch = llama_batch_ext_init(_ctx);
    for (size_t j = 0; j < batch_size; j++) {
      int32_t idx = llama_batch_ext_add_token(batch, 0, tokens[i + j]);
      llama_pos pos = _tokens_physically_used + (llama_pos)j;
      llama_batch_ext_set_pos(batch, idx, &pos);
      // Only the last token in the final batch needs logits for sampling
      if (j == batch_size - 1 && i + batch_size == tokens.size()) {
        llama_batch_ext_set_output_logits(batch, idx, true);
      }
    }
    int result = llama_process(_ctx, LLAMA_PROCESS_TYPE_DECODE, batch);
    if (result == 1) {
      // KV full - make_space_for_tokens will either confirm there's room,
      // or force a full reset (clearing system tokens too) and signal
      // _memory_flush so the caller knows to replay the system prompt.
      if (!make_space_for_tokens((int)batch_size)) {
        set_decode_error(result, (int)i, (int)tokens.size());
        llama_batch_ext_free(batch);
        return false;
      }
      result = llama_process(_ctx, LLAMA_PROCESS_TYPE_DECODE, batch);
    }
    if (result != 0) {
      // No more fallback: if this still fails after a confirmed-clear or
      // confirmed-room retry, it's a genuine, unexpected failure, not
      // something a second flush would fix.
      set_decode_error(result, (int)i, (int)tokens.size());
      llama_batch_ext_free(batch);
      return false;
    }
    _tokens_physically_used += batch_size;
    sync_and_capture_mtp(tokens.data() + i, (int)batch_size, (llama_pos)(_tokens_physically_used - batch_size));
    llama_batch_ext_free(batch);
  }
  return true;
}

bool Llama::configure_sampler() {
  auto sparams = llama_sampler_chain_default_params();
  sparams.no_perf = false;
  llama_sampler *chain = llama_sampler_chain_init(sparams);

  if (_penalty_last_n != 0 && _penalty_repeat != 1.0f) {
    auto n_vocab = llama_vocab_n_tokens(_vocab);
    auto penalties = llama_sampler_init_penalties(n_vocab, _penalty_last_n, _penalty_repeat, _penalty_freq, _penalty_present);
    llama_sampler_chain_add(chain, penalties);
  }
  if (_temperature <= 0.0f) {
    llama_sampler_chain_add(chain, llama_sampler_init_greedy());
  } else {
    if (_top_k > 0) {
      llama_sampler_chain_add(chain, llama_sampler_init_top_k(_top_k));
    }
    if (_top_p < 1.0f || _min_p > 0.0f) {
      llama_sampler_chain_add(chain, llama_sampler_init_top_p(_top_p, 1));
    }
    if (_min_p > 0.0f) {
      llama_sampler_chain_add(chain, llama_sampler_init_min_p(_min_p, 1));
    }
    llama_sampler_chain_add(chain, llama_sampler_init_temp(_temperature));
    llama_sampler_chain_add(chain, llama_sampler_init_dist(_seed));
  }
  if (_sampler) {
    llama_sampler_free(_sampler);
  }
  _sampler = chain;
  return configure_mtp_sampler();
}

// one place for "sample the next anchor", so sampler state never diverges
llama_token Llama::sample_next() {
  if (_mtp.smpl) {
    llama_token tok = common_sampler_sample(_mtp.smpl, _ctx, -1);
    common_sampler_accept(_mtp.smpl, tok, true);
    return tok;
  }
  return llama_sampler_sample(_sampler, _ctx, -1);
}

bool Llama::full_flush_except_system() {
  llama_memory_t mem = llama_get_memory(_ctx);
  llama_pos pos_min = llama_memory_seq_pos_min(mem, 0);
  if (pos_min < 0) {
    return true; // already empty
  }
  llama_pos flush_start = pos_min + _n_system_tokens;
  bool ok = llama_memory_seq_rm(mem, 0, flush_start, -1);
  if (!ok) {
    set_last_error("Failed to flush memory past system tokens");
    return false;
  }
  // The cache no longer holds anything past the system prompt, so the renderer's
  // "past" context must be truncated to match. Otherwise the next delta would be
  // computed against messages that are no longer in the cache and would come out
  // empty, silently dropping the user's message.
  if (_tmpls) {
    _history.erase(std::remove_if(_history.begin(), _history.end(),
                                  [](const pair<string, string> &entry) {
                                    return entry.first != "system";
                                  }),
                   _history.end());
  }
  return true;
}

bool Llama::make_space_for_tokens(int n_tokens) {
  int n_ctx = llama_n_ctx(_ctx);
  if (n_tokens > n_ctx) {
    set_last_error("Too many tokens, increase context size (n_ctx)");
    return false;
  }

  if (_tokens_physically_used + (size_t)n_tokens <= (size_t)n_ctx) {
    return true;
  }

  // Try context shift: keep system tokens, discard middle, shift remaining left
  if (_can_shift && _n_system_tokens > 0) {
    int n_keep    = _n_system_tokens;
    int n_left    = (int)_tokens_physically_used - n_keep;
    int n_discard = n_left / 2;

    int new_used = n_keep + n_left - n_discard;
    if (n_discard > 0 && new_used + n_tokens <= n_ctx) {
      log_write(LEVEL_DEBUG, "llama",
                "HALI: context shift: keep=%d discard=%d new_used=%d requested=%d n_ctx=%d",
                n_keep, n_discard, new_used, n_tokens, n_ctx);

      llama_memory_t mem = llama_get_memory(_ctx);
      llama_memory_seq_rm(mem, 0, n_keep, n_keep + n_discard);
      llama_memory_seq_add(mem, 0, n_keep + n_discard, -1, -n_discard);

      _tokens_physically_used = new_used;

      // MTP draft context positions are now invalid; clear it
      auto *ctx_dft = _mtp.spec_init ? _mtp.spec_init->context() : nullptr;
      if (ctx_dft) {
        llama_memory_clear(llama_get_memory(ctx_dft), true);
      }
      _mtp.buf_clear();
      _mtp.has_pending = false;
      _mtp.anchor = LLAMA_TOKEN_NULL;

      return true;
    }
  }

  // Fall back to full clear
  log_write(LEVEL_DEBUG, "llama",
            "HALI: capacity exhausted, forcing full reset: "
            "used=%zu requested=%d n_ctx=%d can_shift=%d",
            _tokens_physically_used, n_tokens, n_ctx, _can_shift ? 1 : 0);

  llama_memory_clear(llama_get_memory(_ctx), true);
  mtp_reset_state();   // the MTP KV still held the old positions
  _tokens_physically_used = 0;
  _n_system_tokens = 0;
  _memory_flush = true;
  return true;  // room is now available; _memory_flush signals replay
}

vector<llama_token> Llama::tokenize(const string &prompt) {
  vector<llama_token> result;

  int n_prompt = -llama_tokenize(_vocab, prompt.c_str(), prompt.size(), nullptr, 0, true, true);
  if (n_prompt <= 0) {
    set_last_error("Failed to tokenize prompt");
  } else {
    result.reserve(n_prompt);
    result.resize(n_prompt);
    if (llama_tokenize(_vocab, prompt.c_str(), prompt.size(),
                       result.data(), n_prompt, true, true) < 0) {
      set_last_error("Failed to tokenize prompt");
    }
  }
  return result;
}

string Llama::token_to_string(LlamaIter &iter, llama_token tok) const {
  string result;
  char buf[512];
  int n = llama_token_to_piece(_vocab, tok, buf, sizeof(buf), 0, false);
  if (n > 0) {
    // detect repetition - only on non-whitespace tokens, otherwise
    // spaces/newlines trigger false positives almost immediately.
    string piece(buf, n);
    bool is_trivial = piece.find_first_not_of(" \t\n\r") == string::npos;
    if (!is_trivial) {
      if (iter._last_word == piece) {
        if (++iter._repetition_count >= MAX_REPEAT) {
          iter._has_next = false;
        }
      } else {
        iter._repetition_count = 0;
        iter._last_word = piece;
      }
    }

    result.append(buf, n);

    // detect end of max-tokens (emit at most _max_tokens tokens)
    if (++iter._tokens_generated >= _max_tokens) {
      iter._has_next = false;
    }

    // detect stop words (check accumulated tail to catch cross-token boundaries)
    if (iter._has_next && !iter._ignore_stop && !_stop_sequences.empty()) {
      iter._tail.append(buf, n);

      size_t max_stop_len = 0;
      for (const auto &stop : _stop_sequences) {
        if (stop.size() > max_stop_len) {
          max_stop_len = stop.size();
        }
      }

      for (const auto &stop : _stop_sequences) {
        size_t pos = iter._tail.find(stop);
        if (pos != std::string::npos) {
          size_t token_start = iter._tail.size() - result.size();
          if (pos >= token_start) {
            // stop sequence starts within the current token
            result = result.substr(0, pos - token_start);
          } else {
            // stop sequence started in a previous token
            result.clear();
          }
          iter._has_next = false;
          break;
        }
      }

      // trim tail to avoid unbounded growth
      if (max_stop_len > 0 && iter._tail.size() > max_stop_len) {
        iter._tail = iter._tail.substr(iter._tail.size() - max_stop_len);
      }
    }
  }
  return result;
}

void Llama::set_last_error(const string &message) {
  if (!_last_error.empty()) {
    if (_last_error.back() == '\n') {
      _last_error.pop_back();
    }
    _last_error = std::format("{}: {}", message, _last_error);
  } else {
    _last_error = std::format("{} failed", message);
  }
}

void Llama::set_decode_error(int32_t error, int index, int num_tokens) {
  if (error == 1) {
    llama_memory_t mem = llama_get_memory(_ctx);
    llama_pos pos_min = llama_memory_seq_pos_min(mem, 0);
    llama_pos pos_max = llama_memory_seq_pos_max(mem, 0);
    int n_ctx = llama_n_ctx(_ctx);
    int current_used = pos_max - pos_min + 1;
    int space_needed = num_tokens;
    int space_available = n_ctx - current_used;
    set_last_error(std::format("KV exhausted. Reduce batch or context sizes. batchNo:{} requested:{} available:{}",
                               index, space_needed, space_available));
  } else {
    auto message = error == 2 ? "abort" : error == -1 ? "invalid" : "fatal";
    set_last_error(std::format("Failed to decode batch. batchNo:{} error:'{}'", index, message));
  }
}
vector<GgufTensorInfo> Llama::get_gguf_tensors(const string &path) const {
  return engine_get_gguf_tensors(path);
}
vector<GgufTensorInfo> engine_get_gguf_tensors(const string &path) {
  vector<GgufTensorInfo> result;
  struct gguf_init_params params = { false, nullptr };
  struct gguf_context *ctx = gguf_init_from_file(path.c_str(), params);
  if (!ctx) {
    return result;
  }
  int64_t n_tensors = gguf_get_n_tensors(ctx);
  for (int64_t i = 0; i < n_tensors; i++) {
    const char *name = gguf_get_tensor_name(ctx, i);
    if (!name) continue;
    result.push_back({ name, gguf_get_tensor_size(ctx, i) });
  }
  gguf_free(ctx);
  return result;
}

uint64_t engine_detect_vram() {
  ggml_backend_load_all();
  return vram_bytes();
}
