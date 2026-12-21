// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// MTP speculative decoding via llama.cpp's common_speculative API.
//
// One round:
//   1. draft   : common_speculative_draft generates draft tokens
//   2. verify  : ONE target decode of [anchor, d0 .. d(k-1)] at P .. P+k
//   3. accept  : common_sampler_sample_and_accept_n samples each row,
//                keeps the matching prefix, the first mismatch becomes next anchor
//   4. rollback: drop rejected positions from the target KV
//   5. resync  : common_speculative_process keeps the MTP context in sync

#include <algorithm>
#include <vector>
#include <utility>
#include <chrono>
#include "llama.h"
#include "llama_sb.h"
#include "logging.h"
#include "common.h"
#include "speculative.h"
#include "sampling.h"

// ---------------------------------------------------------------------------
// Muse marker detection helpers (testable)

static const char *MUSE_MARKERS[] = {"<|start|>", "<|message|>", "<|eom|>", "<|end|>"};
static const int MUSE_NMARKERS = 4;

size_t Llama::muse_find_marker_static(const string &buf) {
  for (int i = 0; i < MUSE_NMARKERS; i++) {
    size_t pos = buf.find(MUSE_MARKERS[i]);
    if (pos != string::npos) {
      return pos;
    }
  }
  return string::npos;
}

bool Llama::muse_could_be_prefix_static(const string &buf) {
  if (buf.empty()) {
    return false;
  }
  for (int i = 0; i < MUSE_NMARKERS; i++) {
    size_t mlen = strlen(MUSE_MARKERS[i]);
    if (buf.size() <= mlen && buf == string(MUSE_MARKERS[i], buf.size())) {
      return true;
    }
  }
  return false;
}

// ---------------------------------------------------------------------------
// MTP detection & speculative context setup
// ---------------------------------------------------------------------------
void Llama::mtp_init(const LlamaLoad &load) {
  _mtp.n_layers = llama_model_n_layer_nextn(_model);
  if (load.mtp_enabled && _mtp.n_layers > 0) {
    if (log_is_enabled(LEVEL_DEBUG)) {
      log_write(LEVEL_DEBUG, "mtp", "HALI: MTP detected: %d nextn layers", _mtp.n_layers);
    }
    _mtp.spec_params.speculative.types = {COMMON_SPECULATIVE_TYPE_DRAFT_MTP};
    _mtp.spec_params.speculative.draft.n_max = load.mtp_n_max;
    _mtp.spec_params.speculative.draft.n_min = load.mtp_n_min;
    _mtp.spec_params.speculative.draft.p_min = load.mtp_p_min;
    _mtp.spec_params.speculative.draft.ctx_tgt = _ctx;
    _mtp.spec_params.n_batch  = load.n_batch;   // must be >= your largest process() batch
    _mtp.spec_params.n_ubatch = load.n_ubatch;  // match main ctx ubatch for efficient small batches
    _mtp.spec_params.n_outputs_max = _mtp.spec_params.n_outputs_max_per_seq = load.mtp_n_max + 1;
    _mtp.spec_params.speculative.draft.backend_sampling = true;  // draft top-k on GPU
    _mtp.spec_init = common_speculative_init_from_params(_mtp.spec_params, _model, _ctx);
    if (_mtp.spec_init) {
      _mtp.spec_params.speculative.draft.ctx_dft = _mtp.spec_init->context();
      _mtp.spec.reset(common_speculative_init(_mtp.spec_params.speculative, 1));
      _mtp.enabled = true;
      _mtp.n_max = load.mtp_n_max;
      _mtp.n_min = load.mtp_n_min;
      _mtp.p_min = load.mtp_p_min;
      _mtp.adaptive_enabled = load.mtp_adaptive;
      _mtp.adapt.eff_n_max = load.mtp_n_max;
      _mtp.adapt.p_min = load.mtp_p_min;
      _mtp.adapt.n_min = load.mtp_n_min > 0 ? load.mtp_n_min : 1;
      _mtp.adapt.pos_threshold = load.mtp_pos_threshold;
      // pre-allocate per-round buffers (sized to mtp_n_max + 1)
      const int vsize = load.mtp_n_max + 1;
      _mtp.acc_tokens.resize(vsize);
      _mtp.verify_toks.resize(vsize);
      _mtp.verify_pos.resize(vsize);
      _mtp.verify_n_seq.resize(vsize, 1);
      _mtp.verify_seq_ids.resize(vsize, 0);
      _mtp.verify_seq_ptrs.resize(vsize);
      for (int i = 0; i < vsize; ++i) {
        _mtp.verify_seq_ptrs[i] = &_mtp.verify_seq_ids[i];
      }
      _mtp.verify_logits.resize(vsize, 1);
      _mtp.draft_toks.resize(vsize);
      _mtp.spec_batch = common_batch(_ctx);
      if (log_is_enabled(LEVEL_DEBUG)) {
        log_write(LEVEL_DEBUG, "mtp", "HALI: MTP ready: n_max=%d n_min=%d p_min=%.2f", _mtp.n_max, _mtp.n_min, _mtp.p_min);
      }
    } else {
      if (log_is_enabled(LEVEL_DEBUG)) {
        log_write(LEVEL_DEBUG, "mtp", "HALI: MTP speculative init failed, continuing without speculative decoding");
      }
      _mtp.n_layers = 0;
    }
  } else if (_mtp.n_layers > 0) {
    if (log_is_enabled(LEVEL_DEBUG)) {
      log_write(LEVEL_DEBUG, "mtp", "HALI: MTP available (%d layers) but disabled", _mtp.n_layers);
    }
    _mtp.n_layers = 0;
  }
}

// ---------------------------------------------------------------------------
// Feed a decoded batch to the speculative context (replaces sync_and_capture_mtp)
// ---------------------------------------------------------------------------
void Llama::sync_and_capture_mtp(const llama_token *tokens, int n_tokens, llama_pos pos_start) {
  // Feed the recent-token ring buffer and suffix drafter (always, even if MTP is off)
  for (int i = 0; i < n_tokens; ++i) {
    push_recent(tokens[i]);
  }
  if (_suffix_enabled) {
    _suffix.add_context(tokens, n_tokens);
  }

  if (!_mtp.enabled || !_mtp.spec || n_tokens <= 0) {
    return;
  }
  mtp_trim_draft(pos_start);
  _mtp.spec_batch.clear();
  for (int i = 0; i < n_tokens; ++i) {
    _mtp.spec_batch.add(tokens[i], pos_start + i, 0, true);
  }
  if (!common_speculative_process(_mtp.spec.get(), _mtp.spec_batch)) {
    if (log_is_enabled(LEVEL_DEBUG)) {
      log_write(LEVEL_DEBUG, "mtp", "HALI: MTP: speculative process failed: %s", _last_error.c_str());
      auto * ctx_dft = _mtp.spec_init ? _mtp.spec_init->context() : nullptr;
      if (ctx_dft) {
        const llama_pos dft_pos_min = llama_memory_seq_pos_min(llama_get_memory(ctx_dft), 0);
        const llama_pos dft_pos_max = llama_memory_seq_pos_max(llama_get_memory(ctx_dft), 0);
        log_write(LEVEL_DEBUG, "mtp", "HALI: MTP: ctx_dft pos range [%d, %d], batch pos [%d, %d]",
                      (int)dft_pos_min, (int)dft_pos_max, (int)pos_start, (int)(pos_start + n_tokens - 1));
      }
    }
    _last_error.clear();
    _mtp.enabled = false;
    _mtp.disabled_permanently = true;
  }
}

// ---------------------------------------------------------------------------
// Drop draft-context KV entries at positions >= from, so process()/draft()
// can rewrite them (llama requires strictly increasing positions per sequence)
// ---------------------------------------------------------------------------
void Llama::mtp_trim_draft(llama_pos from) {
  auto *ctx_dft = _mtp.spec_init ? _mtp.spec_init->context() : nullptr;
  if (ctx_dft) {
    llama_memory_seq_rm(llama_get_memory(ctx_dft), 0, from, -1);
  }
}

// ---------------------------------------------------------------------------
// Roll back target and draft KV entries for tokens that were committed by
// mtp_round but never emitted to the caller (early termination).
// n_unemitted = number of trailing KV positions to remove.
// ---------------------------------------------------------------------------
void Llama::mtp_rollback_unemitted(int n_unemitted) {
  if (n_unemitted <= 0) {
    return;
  }
  const llama_pos keep_end = (llama_pos)(_tokens_physically_used - n_unemitted);
  llama_memory_seq_rm(llama_get_memory(_ctx), 0, keep_end, -1);
  mtp_trim_draft(keep_end);
  _tokens_physically_used -= n_unemitted;
  log_write(LEVEL_DEBUG, "mtp", "HALI: MTP: rolled back %d unemitted KV tokens (keep_end=%d)",
                n_unemitted, (int)keep_end);
}

// ---------------------------------------------------------------------------
// Suffix drafter fallback with hysteresis band.
// Enter suffix mode: no drafts (immediate) or sustained very low acceptance.
// Exit suffix mode: acceptance has clearly recovered.
// The band (0.10 in / 0.25 out) prevents flapping at the boundary.
// ---------------------------------------------------------------------------
void Llama::mtp_suffix_fallback(int &k, bool &from_suffix) {
  if (_suffix_enabled) {
    double win_frac = (_mtp.win_drafted > 0)
      ? (double)_mtp.win_accepted / (double)_mtp.win_drafted : 1.0;
    if (!_mtp.suffix_active) {
      if (k == 0 || (_mtp.win_filled > 8 && win_frac < 0.10)) {
        _mtp.suffix_active = true;
        if (log_is_enabled(LEVEL_DEBUG)) {
          log_write(LEVEL_DEBUG, "mtp", "HALI: MTP: entering suffix mode (win_frac=%.2f)", win_frac);
        }
      }
    } else {
      if (_mtp.win_filled > 8 && win_frac > 0.25) {
        _mtp.suffix_active = false;
        if (log_is_enabled(LEVEL_DEBUG)) {
          log_write(LEVEL_DEBUG, "mtp", "HALI: MTP: exiting suffix mode (win_frac=%.2f)", win_frac);
        }
      }
    }
  }

  if (_suffix_enabled && _mtp.suffix_active) {
    llama_token recent[RECENT_BUF_SIZE];
    if (get_recent(recent, _suffix_ngram)) {
      auto suffix_drafts = _suffix.draft(recent, _suffix_ngram, _suffix_max_draft);
      if (!suffix_drafts.empty()) {
        _mtp.draft_toks = std::move(suffix_drafts);
        k = (int)_mtp.draft_toks.size();
        from_suffix = true;
        _mtp.suffix_hits++;
        if (log_is_enabled(LEVEL_DEBUG)) {
          log_write(LEVEL_DEBUG, "mtp", "HALI: MTP: suffix fallback: %d draft tokens", k);
        }
      } else {
        _mtp.suffix_misses++;
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Update timing, sliding-window stats, and logging after a speculative round.
// ---------------------------------------------------------------------------
void Llama::mtp_update_stats(int k, int n_acc, bool from_suffix, int limit,
                             std::chrono::high_resolution_clock::time_point t0,
                             std::chrono::high_resolution_clock::time_point t1,
                             std::chrono::high_resolution_clock::time_point t_end) {
  _mtp.time_gpu += std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
  _mtp.time_cpu += std::chrono::duration_cast<std::chrono::microseconds>(t_end - t1).count();

  ++_mtp.rounds;
  _mtp.drafted += k;
  _mtp.accepted += n_acc;
  if (from_suffix) {
    _mtp.suffix_rounds++;
    _mtp.suffix_drafted += k;
    _mtp.suffix_accepted += n_acc;
  }
  // update sliding window
  if (_mtp.win_filled == MtpState::WIN) {
    _mtp.win_drafted  -= _mtp.win[_mtp.win_idx].drafted;
    _mtp.win_accepted -= _mtp.win[_mtp.win_idx].accepted;
  }
  {
    auto &w = _mtp.win[_mtp.win_idx];
    w.drafted  = k;
    w.accepted = n_acc;
    w.source   = from_suffix ? 1 : 0;
    for (int i = 0; i < 4; ++i) {
      w.pos_acc[i] = (i < n_acc) ? 1 : 0;
    }
  }
  _mtp.win_drafted  += k;
  _mtp.win_accepted += n_acc;
  _mtp.win_idx = (_mtp.win_idx + 1) % MtpState::WIN;
  if (_mtp.win_filled < MtpState::WIN) { _mtp.win_filled++; }
  if (log_is_enabled(LEVEL_DEBUG)) {
    const long gpu_us = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
    const long cpu_us = std::chrono::duration_cast<std::chrono::microseconds>(t_end - t1).count();
    log_write(LEVEL_DEBUG, "mtp", "HALI: MTP: %d/%d accepted (limit=%d) gpu=%ld cpu=%ld",
                  n_acc, k, limit, gpu_us, cpu_us);
  }
  if (_mtp.rounds % 128 == 0) {
    if (log_is_enabled(LEVEL_DEBUG)) {
      const double r = (double)_mtp.rounds;
      log_write(LEVEL_DEBUG, "mtp",
                    "HALI: MTP: %llu rounds, %.2f tok/rnd, accept %.0f%% | "
                    "gpu %.1f cpu %.1f (us) | n_max=%d p_min=%.2f n_min=%d",
                    (unsigned long long)_mtp.rounds,
                    1.0 + (double)_mtp.accepted / r,
                    _mtp.drafted ? 100.0 * (double)_mtp.accepted / (double)_mtp.drafted : 0.0,
                    (double)_mtp.time_gpu / r,
                    (double)_mtp.time_cpu / r,
                    _mtp.adapt.eff_n_max,
                    (double)_mtp.adapt.p_min,
                    _mtp.adapt.n_min);
    }
  }
  if (++_mtp.adapt.eval_counter >= 32) {
    mtp_adapt_eval();
  }
}

// ---------------------------------------------------------------------------
// One speculative round: draft + verify + accept
// ---------------------------------------------------------------------------
bool Llama::mtp_round(llama_token anchor, vector<llama_token> &accepted, llama_token &next) {
  accepted.clear();
  const llama_pos P = (llama_pos)_tokens_physically_used;
  const int room = _mtp.n_ctx - (int)P - 1;
  int limit = _mtp.adapt.eff_n_max;
  limit = std::min({limit, _mtp.n_batch - 1, room});
  if (limit != _mtp.last_limit && log_is_enabled(LEVEL_DEBUG)) {
    log_write(LEVEL_DEBUG, "mtp", "HALI: MTP: adaptive limit %d -> %d (eff_n_max=%d)",
                  _mtp.last_limit, limit, _mtp.adapt.eff_n_max);
  }
  _mtp.last_limit = limit;
  if (limit <= 0) {
    return false;
  }

  // ---- 1. generate draft tokens -------------------------------------------
  auto t0 = std::chrono::high_resolution_clock::now();
  _mtp.draft_toks.clear();
  {
    auto &dp = common_speculative_get_draft_params(_mtp.spec.get(), 0);
    dp.drafting = true;
    dp.n_max = limit;
    // NOTE: p_min is baked into the speculative object at init time.
    // _mtp.adapt.p_min tracks the ideal value; wiring it to the API
    // requires per-round p_min support in common_speculative_draft_params.
    dp.pos0 = P;
    dp.id_last = anchor;
    dp.result = &_mtp.draft_toks;
    common_speculative_draft(_mtp.spec.get());
  }

  int k = (int)_mtp.draft_toks.size();
  bool from_suffix = false;

  // ---- 1b. suffix fallback with hysteresis band ---------------------------
  mtp_suffix_fallback(k, from_suffix);

  if (k == 0) {
    // no drafts generated: just decode the anchor normally
    // (drafting may have left speculative entries in ctx_dft, clear them
    // so the decode_anchor -> process() call can write position P)
    mtp_trim_draft(P);
    return false;
  }

  // ---- 2. verify: single target pass over [anchor, d0..d(k-1)] ------------
  {
    const int n = 1 + k;
    _mtp.verify_toks[0] = anchor;
    _mtp.verify_pos[0]  = P;
    for (int i = 0; i < k; ++i) {
      _mtp.verify_toks[i + 1] = _mtp.draft_toks[i];
      _mtp.verify_pos[i + 1]  = P + 1 + i;
    }

    auto * batch = llama_batch_ext_init(_ctx);
    for (int j = 0; j < n; j++) {
      int32_t idx = llama_batch_ext_add_token(batch, _mtp.verify_seq_ptrs[j][0], _mtp.verify_toks[j]);
      for (int s = 1; s < _mtp.verify_n_seq[j]; s++) {
        llama_batch_ext_add_seq(batch, idx, _mtp.verify_seq_ptrs[j][s]);
      }
      llama_batch_ext_set_pos(batch, idx, &_mtp.verify_pos[j]);
      llama_batch_ext_set_output_logits(batch, idx, _mtp.verify_logits[j] != 0);
    }

    const int rc = llama_process(_ctx, LLAMA_PROCESS_TYPE_DECODE, batch);
    llama_batch_ext_free(batch);
    if (rc != 0) {
      if (log_is_enabled(LEVEL_DEBUG)) {
        log_write(LEVEL_DEBUG, "mtp", "HALI: MTP: verify decode failed rc=%d (k=%d pos=%d)", rc, k, (int)P);
      }
      llama_memory_seq_rm(llama_get_memory(_ctx), 0, P, -1);
      mtp_trim_draft(P);
      _mtp.enabled = false;
      _mtp.disabled_permanently = true;
      return false;
    }
  }
  auto t1 = std::chrono::high_resolution_clock::now();

  // ---- 3. feed the verify batch to the speculative context ----------------
  // drafting wrote speculative entries at P.. into ctx_dft: remove them first,
  // otherwise process() fails with "inconsistent sequence positions"
  // (process() only trims internally when chain_heads=true, i.e. n_mtp_layers>1)
  {
    mtp_trim_draft(P);
    _mtp.spec_batch.clear();
    const int n = 1 + k;
    for (int i = 0; i < n; ++i) {
      _mtp.spec_batch.add(_mtp.verify_toks[i], _mtp.verify_pos[i], 0, true);
    }
    if (!common_speculative_process(_mtp.spec.get(), _mtp.spec_batch)) {
      if (log_is_enabled(LEVEL_DEBUG)) {
        log_write(LEVEL_DEBUG, "mtp", "HALI: MTP: speculative process (verify) failed: %s, disabling MTP", _last_error.c_str());
      }
      _last_error.clear();
      // the draft head is now out of sync with the target: stop using it.
      // this round's verify results are still valid, so finish it below.
      _mtp.enabled = false;
      _mtp.disabled_permanently = true;
    }
  }

  // ---- 4. sample and accept ------------------------------------------------
  // common_sampler_sample_and_accept_n returns at least 1 token, up to k+1.
  // ids[0..n_acc-1] are the accepted draft tokens, ids.back() is the next token
  // (either the mismatch correction or the bonus token after a full accept).
  auto ids = common_sampler_sample_and_accept_n(_mtp.smpl, _ctx, _mtp.draft_toks);

  const int n_acc = (int)ids.size() - 1;  // number of draft tokens accepted
  next = ids.back();

  for (int i = 0; i < n_acc; ++i) {
    accepted.push_back(ids[i]);
  }

  // ---- 5. inform the speculative context of the acceptance ----------------
  // Skip when drafts came from the suffix drafter (MTP head didn't generate them)
  if (!from_suffix) {
    common_speculative_accept(_mtp.spec.get(), 0, (uint16_t)n_acc);
  }

  // ---- 6. rollback rejected positions --------------------------------------
  if (n_acc < k) {
    const llama_pos keep_end = P + n_acc + 1;  // [P, keep_end) stays committed
    mtp_trim_draft(keep_end);  // drop rejected rows from the draft cache too
    if (!llama_memory_seq_rm(llama_get_memory(_ctx), 0, keep_end, -1)) {
      if (log_is_enabled(LEVEL_DEBUG)) {
        log_write(LEVEL_DEBUG, "mtp", "HALI: MTP: seq_rm failed, disabling MTP");
      }
      _mtp.enabled = false;
      _mtp.disabled_permanently = true;
      return false;
    }
  }

  _tokens_physically_used += n_acc + 1;

  // ---- timing: gpu = draft+verify, cpu = process+sample+rollback -----------
  auto t_end = std::chrono::high_resolution_clock::now();
  mtp_update_stats(k, n_acc, from_suffix, limit, t0, t1, t_end);
  return true;
}

// ---------------------------------------------------------------------------
// Compute the effective n_max from per-position acceptance rates.
// Returns the largest k such that pos_rate[0..k-1] are all above pos_threshold.
// ---------------------------------------------------------------------------
int Llama::compute_effective_n_max() {
  if (_mtp.win_filled < 16) {
    return _mtp.n_max;  // not enough data, use config ceiling
  }
  int k = 0;
  for (int i = 0; i < _mtp.n_max; ++i) {
    // Only count entries where position i was actually drafted.
    // Positions above the current eff_n_max were never attempted, so
    // their pos_acc is 0 by default — not evidence of rejection.
    int drafted_at_i = 0;
    int sum = 0;
    for (int j = 0; j < _mtp.win_filled; ++j) {
      if (_mtp.win[j].drafted > i) {
        drafted_at_i++;
        sum += _mtp.win[j].pos_acc[i];
      }
    }
    // If position i was rarely drafted in this window, we lack reliable
    // data — treat it as a pass (optimistic) so the limit can recover.
    if (drafted_at_i < _mtp.win_filled / 2) {
      k = i + 1;
      continue;
    }
    double rate = (double)sum / (double)drafted_at_i;
    // Hysteresis: extending beyond current eff_n_max requires a higher bar
    double threshold = (i >= _mtp.adapt.eff_n_max)
      ? _mtp.adapt.pos_threshold + 0.05
      : _mtp.adapt.pos_threshold;
    if (rate < threshold) break;
    k = i + 1;
  }
  return std::max(k, 1);  // always draft at least 1
}

// ---------------------------------------------------------------------------
// Adapt p_min based on the window acceptance fraction.
// High fraction → MTP head is too conservative → lower p_min.
// Low fraction  → MTP head is drafting low-quality tokens → raise p_min.
// ---------------------------------------------------------------------------
void Llama::adapt_p_min() {
  if (_mtp.win_drafted == 0) return;
  double frac = (double)_mtp.win_accepted / (double)_mtp.win_drafted;
  if (frac > 0.80 && _mtp.adapt.p_min > 0.0f) {
    float old = _mtp.adapt.p_min;
    _mtp.adapt.p_min = std::max(0.0f, _mtp.adapt.p_min - 0.05f);
    if (log_is_enabled(LEVEL_DEBUG)) {
      log_write(LEVEL_DEBUG, "mtp",
                    "HALI: MTP: adaptive p_min %.2f -> %.2f (win_frac=%.2f)",
                    old, _mtp.adapt.p_min, frac);
    }
  } else if (frac < 0.30 && _mtp.adapt.p_min < 0.50f) {
    float old = _mtp.adapt.p_min;
    _mtp.adapt.p_min = std::min(0.50f, _mtp.adapt.p_min + 0.05f);
    if (log_is_enabled(LEVEL_DEBUG)) {
      log_write(LEVEL_DEBUG, "mtp",
                    "HALI: MTP: adaptive p_min %.2f -> %.2f (win_frac=%.2f)",
                    old, _mtp.adapt.p_min, frac);
    }
  }
}

// ---------------------------------------------------------------------------
// Circuit breaker: if position 0 acceptance is consistently very low,
// allow zero drafts (n_min=0). Restore when it recovers.
// ---------------------------------------------------------------------------
void Llama::adapt_n_min() {
  if (_mtp.win_filled < MtpState::WIN) return;
  int sum = 0;
  for (int j = 0; j < _mtp.win_filled; ++j) {
    sum += _mtp.win[j].pos_acc[0];
  }
  double rate0 = (double)sum / (double)_mtp.win_filled;
  if (rate0 < 0.15 && _mtp.adapt.n_min > 0) {
    if (log_is_enabled(LEVEL_DEBUG)) {
      log_write(LEVEL_DEBUG, "mtp",
                    "HALI: MTP: adaptive n_min %d -> 0 (pos_rate[0]=%.2f < 0.15)",
                    _mtp.adapt.n_min, rate0);
    }
    _mtp.adapt.n_min = 0;
  } else if (rate0 > 0.40 && _mtp.adapt.n_min == 0) {
    if (log_is_enabled(LEVEL_DEBUG)) {
      log_write(LEVEL_DEBUG, "mtp",
                    "HALI: MTP: adaptive n_min 0 -> 1 (pos_rate[0]=%.2f > 0.40)",
                    rate0);
    }
    _mtp.adapt.n_min = 1;
  }
}

// ---------------------------------------------------------------------------
// Meta-adaptation: tune the pos_threshold itself based on long-term
// acceptance rate. High overall rate → be more aggressive (raise threshold).
// Low overall rate → be more conservative (lower threshold).
// ---------------------------------------------------------------------------
void Llama::adapt_pos_threshold() {
  if (_mtp.win_drafted == 0) return;
  double frac = (double)_mtp.win_accepted / (double)_mtp.win_drafted;
  if (frac > 0.70 && _mtp.adapt.pos_threshold < 0.40f) {
    float old = _mtp.adapt.pos_threshold;
    _mtp.adapt.pos_threshold = std::min(0.50f, _mtp.adapt.pos_threshold + 0.05f);
    if (log_is_enabled(LEVEL_DEBUG)) {
      log_write(LEVEL_DEBUG, "mtp",
                    "HALI: MTP: adaptive pos_threshold %.2f -> %.2f (win_frac=%.2f)",
                    old, _mtp.adapt.pos_threshold, frac);
    }
  } else if (frac < 0.30 && _mtp.adapt.pos_threshold > 0.20f) {
    float old = _mtp.adapt.pos_threshold;
    _mtp.adapt.pos_threshold = std::max(0.15f, _mtp.adapt.pos_threshold - 0.05f);
    if (log_is_enabled(LEVEL_DEBUG)) {
      log_write(LEVEL_DEBUG, "mtp",
                    "HALI: MTP: adaptive pos_threshold %.2f -> %.2f (win_frac=%.2f)",
                    old, _mtp.adapt.pos_threshold, frac);
    }
  }
}

// ---------------------------------------------------------------------------
// Adaptive parameter evaluation — called every 32 rounds (one full window).
// Adjusts eff_n_max, p_min, n_min, and pos_threshold based on accumulated
// acceptance experience.
// ---------------------------------------------------------------------------
void Llama::mtp_adapt_eval() {
  if (!_mtp.adaptive_enabled) {
    _mtp.adapt.eval_counter = 0;
    return;
  }
  if (_mtp.adapt.cooldown > 0) {
    _mtp.adapt.cooldown--;
    _mtp.adapt.eval_counter = 0;
    return;
  }
  if (_mtp.win_filled < MtpState::WIN) {
    _mtp.adapt.eval_counter = 0;
    return;
  }

  // --- compute windowed t/s from timing deltas ---------------------------
  {
    uint64_t gpu_delta = _mtp.time_gpu - _mtp.adapt.time_gpu_at_eval;
    uint64_t cpu_delta = _mtp.time_cpu - _mtp.adapt.time_cpu_at_eval;
    _mtp.adapt.time_gpu_at_eval = _mtp.time_gpu;
    _mtp.adapt.time_cpu_at_eval = _mtp.time_cpu;
    double window_time_s = (double)(gpu_delta + cpu_delta) / 1e6;
    double window_tokens = (double)_mtp.win_filled + (double)_mtp.win_accepted;
    _mtp.adapt.current_tps = window_time_s > 0.0 ? window_tokens / window_time_s : 0.0;
  }

  // --- track best settings ------------------------------------------------
  if (_mtp.adapt.current_tps > 0.0) {
    if (!_mtp.adapt.best.valid || _mtp.adapt.current_tps > _mtp.adapt.best.tps) {
      _mtp.adapt.best.eff_n_max     = _mtp.adapt.eff_n_max;
      _mtp.adapt.best.p_min         = _mtp.adapt.p_min;
      _mtp.adapt.best.n_min         = _mtp.adapt.n_min;
      _mtp.adapt.best.pos_threshold = _mtp.adapt.pos_threshold;
      _mtp.adapt.best.tps           = _mtp.adapt.current_tps;
      _mtp.adapt.best.valid         = true;
      if (log_is_enabled(LEVEL_DEBUG)) {
        log_write(LEVEL_DEBUG, "mtp",
                      "HALI: MTP: new best t/s %.1f (n_max=%d p_min=%.2f n_min=%d pos_thr=%.2f)",
                      _mtp.adapt.best.tps, _mtp.adapt.best.eff_n_max,
                      _mtp.adapt.best.p_min, _mtp.adapt.best.n_min,
                      _mtp.adapt.best.pos_threshold);
      }
    }
  }

  // 1. per-position n_max
  int new_nmax = compute_effective_n_max();
  if (new_nmax != _mtp.adapt.eff_n_max) {
    if (log_is_enabled(LEVEL_DEBUG)) {
      log_write(LEVEL_DEBUG, "mtp", "HALI: MTP: adaptive n_max %d -> %d", _mtp.adapt.eff_n_max, new_nmax);
    }
    _mtp.adapt.eff_n_max = new_nmax;
    _mtp.adapt.cooldown = 96;  // 3 windows to stabilise at the new limit
  }

  // 2. p_min — disabled: the adapted value is never wired to the draft API
  // (p_min is baked into the speculative object at init time). Re-enable
  // once common_speculative_draft_params supports per-round p_min.
  // adapt_p_min();

  // 3. n_min (circuit breaker)
  adapt_n_min();

  // 4. meta: pos_threshold
  adapt_pos_threshold();

  // 5. Hard reversion to best when t/s drops below 80% of best.
  // Snap directly (not interpolate) and enter a longer cooldown so the
  // window stabilises before the next adaptation cycle.
  if (_mtp.adapt.best.valid && _mtp.adapt.current_tps < _mtp.adapt.best.tps * 0.80) {
    _mtp.adapt.eff_n_max     = _mtp.adapt.best.eff_n_max;
    _mtp.adapt.n_min         = _mtp.adapt.best.n_min;
    _mtp.adapt.p_min         = _mtp.adapt.best.p_min;
    _mtp.adapt.pos_threshold = _mtp.adapt.best.pos_threshold;
    _mtp.adapt.cooldown      = 96;  // 3 windows of stability
    if (log_is_enabled(LEVEL_DEBUG)) {
      log_write(LEVEL_DEBUG, "mtp",
                    "HALI: MTP: reverting to best (tps %.1f < %.1f*0.8): "
                    "n_max=%d p_min=%.2f n_min=%d pos_thr=%.2f cooldown=96",
                    _mtp.adapt.current_tps, _mtp.adapt.best.tps,
                    _mtp.adapt.eff_n_max, _mtp.adapt.p_min,
                    _mtp.adapt.n_min, _mtp.adapt.pos_threshold);
    }
  }

  // 6. suffix adaptation (plan 08)
  if (_suffix_enabled && !_mtp.suffix_disabled) {
    // --- hit rate circuit breaker (only evaluate when suffix is primary) ---
    if (_mtp.suffix_active) {
      int total_lookups = _mtp.suffix_hits + _mtp.suffix_misses;
      if (total_lookups >= 64) {
        double hit_rate = (double)_mtp.suffix_hits / (double)total_lookups;
        if (hit_rate < 0.05) {
          _mtp.suffix_low_hit_streak++;
          if (log_is_enabled(LEVEL_DEBUG)) {
            log_write(LEVEL_DEBUG, "mtp",
                          "HALI: MTP: suffix hit rate %.1f%% over %d lookups (streak=%d)",
                          hit_rate * 100.0, total_lookups, _mtp.suffix_low_hit_streak);
          }
          if (_mtp.suffix_low_hit_streak >= 3) {
            _mtp.suffix_disabled = true;
            _mtp.suffix_active = false;
            if (log_is_enabled(LEVEL_DEBUG)) {
              log_write(LEVEL_DEBUG, "mtp",
                            "HALI: MTP: suffix DISABLED (hit rate < 5%% for 3 consecutive evals)");
            }
          }
        } else {
          _mtp.suffix_low_hit_streak = 0;
        }
        _mtp.suffix_hits = 0;
        _mtp.suffix_misses = 0;
      }
    }
    // --- adapt suffix_max_draft with recovery path ---
    if (_mtp.win_filled >= 16) {
      int suffix_entries = 0;
      int suffix_pos1_acc = 0;
      for (int j = 0; j < _mtp.win_filled; ++j) {
        if (_mtp.win[j].source == 1) {
          suffix_entries++;
          suffix_pos1_acc += _mtp.win[j].pos_acc[1];
        }
      }
      if (suffix_entries >= 8) {
        double pos1_rate = (double)suffix_pos1_acc / (double)suffix_entries;
        if (_suffix_max_draft > 1 && pos1_rate < 0.15) {
          if (log_is_enabled(LEVEL_DEBUG)) {
            log_write(LEVEL_DEBUG, "mtp",
                          "HALI: MTP: suffix pos_acc[1]=%.2f over %d entries — dropping suffix_max_draft to 1",
                          pos1_rate, suffix_entries);
          }
          _suffix_max_draft = 1;
        } else if (_suffix_max_draft == 1 && pos1_rate > 0.40) {
          if (log_is_enabled(LEVEL_DEBUG)) {
            log_write(LEVEL_DEBUG, "mtp",
                          "HALI: MTP: suffix pos_acc[1]=%.2f over %d entries — restoring suffix_max_draft to 2",
                          pos1_rate, suffix_entries);
          }
          _suffix_max_draft = 2;
        }
      }
    }
  }

  _mtp.adapt.eval_counter = 0;
}

// ---------------------------------------------------------------------------
// wipe everything MTP related (after a context flush / reset).
// Callers clear the target KV first, this empties the draft context to match.
// ---------------------------------------------------------------------------
void Llama::mtp_reset_state() {
  _mtp.buf_clear();
  _mtp.has_pending = false;
  _mtp.anchor = LLAMA_TOKEN_NULL;
  for (auto &e : _mtp.win) { e = {0, 0, {}}; }
  _mtp.win_idx      = 0;
  _mtp.win_filled   = 0;
  _mtp.win_drafted  = 0;
  _mtp.win_accepted = 0;
  _mtp.last_limit   = 0;
  _mtp.adapt.eval_counter  = 0;
  _mtp.adapt.cooldown      = 0;
  // reset suffix stats
  _mtp.suffix_rounds   = 0;
  _mtp.suffix_drafted  = 0;
  _mtp.suffix_accepted = 0;
  _mtp.suffix_hits     = 0;
  _mtp.suffix_misses   = 0;
  _mtp.suffix_active   = false;
  _mtp.suffix_low_hit_streak = 0;
  _mtp.suffix_disabled = false;
  // Clear suffix drafter and recent buffer
  _suffix.clear();
  clear_recent();
  // reset adaptive params to config defaults so a new session
  // doesn't inherit a ratcheted-down state from the previous one
  _mtp.adapt.eff_n_max     = _mtp.n_max;
  _mtp.adapt.p_min         = _mtp.p_min;
  _mtp.adapt.n_min         = _mtp.n_min > 0 ? _mtp.n_min : 1;
  _mtp.adapt.pos_threshold = 0.30f;

  auto *ctx_dft = _mtp.spec_init ? _mtp.spec_init->context() : nullptr;
  if (!_mtp.spec || !ctx_dft) {
    return;  // MTP not set up (e.g. the call from the constructor)
  }

  // reuse the speculative object and draft context, only empty the draft KV
  llama_memory_clear(llama_get_memory(ctx_dft), true);

  // re-enable MTP after a context reset, unless it was disabled due to a
  // permanent failure (e.g. speculative process or verify decode error)
  if (!_mtp.disabled_permanently) {
    _mtp.enabled = true;
  }
}

bool Llama::configure_mtp_sampler() {
  if (_mtp.enabled) {
    if (_mtp.smpl) {
      common_sampler_free(_mtp.smpl);
      _mtp.smpl = nullptr;
    }
    const bool greedy = _temperature <= 0.0f;
    // defaults are NOT neutral (top_k=40, top_p=0.95, ...)
    common_params_sampling sp;
    sp.seed             = _seed;
    sp.temp             = _temperature;
    sp.top_k            = greedy ? 0 : _top_k;
    sp.top_p            = greedy ? 1.0f : _top_p;
    sp.min_p            = greedy ? 0.0f : _min_p;
    sp.penalty_last_n   = _penalty_last_n;
    sp.penalty_repeat   = _penalty_repeat;
    sp.penalty_freq     = _penalty_freq;
    sp.penalty_present  = _penalty_present;
    _mtp.smpl = common_sampler_init(_model, sp);
    if (!_mtp.smpl) {
      set_last_error("failed to initialize MTP sampler");
      return false;
    }
  }
  return true;
}

bool Llama::decode_anchor(llama_token tok) {
  auto t0 = std::chrono::high_resolution_clock::now();
  auto * batch = llama_batch_ext_init(_ctx);
  int32_t idx = llama_batch_ext_add_token(batch, 0, tok);
  llama_pos pos = _tokens_physically_used;
  llama_batch_ext_set_pos(batch, idx, &pos);
  llama_batch_ext_set_output_logits(batch, idx, true);
  if (llama_process(_ctx, LLAMA_PROCESS_TYPE_DECODE, batch)) {
    llama_batch_ext_free(batch);
    return false;
  }
  llama_batch_ext_free(batch);
  _tokens_physically_used += 1;
  sync_and_capture_mtp(&tok, 1, (llama_pos)(_tokens_physically_used - 1));
  _mtp.time_cpu += std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::high_resolution_clock::now() - t0).count();
  return true;
}

string Llama::emit_token(LlamaIter &iter, llama_token tok) {
  if (llama_vocab_is_eog(_vocab, tok)) {
    iter._has_next = false;
    // Roll back any accepted drafts still in KV but never emitted to the caller
    int n_unemitted = _mtp.buf_empty() ? 0 : _mtp.buf_size() - 1;
    mtp_rollback_unemitted(n_unemitted);
    _mtp.buf_clear();
    _mtp.has_pending = false;
    _muse_state = MUSE_IDLE;
    _muse_recipient.clear();
    _muse_header_buf.clear();
    _muse_detect_buf.clear();
    return "";
  }

  // Muse output filter: parse <|start|>assistant to=ROLE<|message|>content<|eom|>
  // blocks and suppress "self" (reasoning) blocks. Only "commentary" and "user"
  // blocks are emitted to the UI.
  if (_is_muse) {
    iter._tokens_generated++;
    char buf[512];
    int n_piece = llama_token_to_piece(_vocab, tok, buf, sizeof(buf), 0, true);
    string piece = (n_piece > 0) ? string(buf, n_piece) : "";

    // Structural markers — suppress and transition state
    if (piece == "<|start|>") {
      if (log_is_enabled(LEVEL_DEBUG)) {
        log_write(LEVEL_DEBUG, "muse", "IDLE->HEADER: <|start|>");
      }
      _muse_state = MUSE_HEADER;
      _muse_recipient.clear();
      _muse_header_buf.clear();
      return "";
    }
    if (piece == "<|message|>") {
      _muse_recipient = parse_muse_recipient(_muse_header_buf);
      if (log_is_enabled(LEVEL_DEBUG)) {
        log_write(LEVEL_DEBUG, "muse", "HEADER->CONTENT: <|message|> header='%s' recipient='%s'",
                  _muse_header_buf.c_str(), _muse_recipient.c_str());
      }
      _muse_state = MUSE_CONTENT;
      _muse_header_buf.clear();
      return "";
    }
    if (piece == "<|eom|>" || piece == "<|end|>") {
      if (log_is_enabled(LEVEL_DEBUG)) {
        log_write(LEVEL_DEBUG, "muse", "CONTENT->IDLE: %s recipient='%s'", piece.c_str(), _muse_recipient.c_str());
      }
      _muse_state = MUSE_IDLE;
      _muse_recipient.clear();
      _muse_header_buf.clear();
      return "";
    }

    // State-driven handling for non-marker tokens
    if (_muse_state == MUSE_HEADER) {
      if (n_piece > 0) {
        _muse_header_buf.append(buf, n_piece);
      }
      // Scan for <|message|> which may be split across tokens
      size_t mpos = _muse_header_buf.find("<|message|>");
      if (mpos != string::npos) {
        _muse_recipient = parse_muse_recipient(_muse_header_buf.substr(0, mpos));
        if (log_is_enabled(LEVEL_DEBUG)) {
          log_write(LEVEL_DEBUG, "muse", "HEADER->CONTENT (split): header='%s' recipient='%s' remainder='%s'",
                    _muse_header_buf.substr(0, mpos).c_str(), _muse_recipient.c_str(),
                    _muse_header_buf.substr(mpos + 12).c_str());
        }
        _muse_detect_buf = _muse_header_buf.substr(mpos + 12);
        _muse_header_buf.clear();
        _muse_state = MUSE_CONTENT;
        if (_muse_recipient == "self") {
          size_t ep = _muse_detect_buf.find("<|eom|>");
          if (ep == string::npos) {
            ep = _muse_detect_buf.find("<|end|>");
          }
          if (ep != string::npos) {
            _muse_detect_buf.erase(0, ep + 8);
            _muse_state = MUSE_IDLE;
            _muse_recipient.clear();
            return _muse_detect_buf;
          }
          return "";
        }
        size_t ep2 = _muse_detect_buf.find("<|eom|>");
        if (ep2 == string::npos) {
          ep2 = _muse_detect_buf.find("<|end|>");
        }
        if (ep2 != string::npos) {
          string vis = _muse_detect_buf.substr(0, ep2);
          _muse_detect_buf.erase(0, ep2 + 8);
          _muse_state = MUSE_IDLE;
          _muse_recipient.clear();
          return vis;
        }
        string out = _muse_detect_buf;
        _muse_detect_buf.clear();
        return out;
      }
      return "";
    }
    if (_muse_state == MUSE_CONTENT) {
      if (_muse_recipient == "self") {
        // Still need to detect <|eom|>/<|end|> even in suppressed blocks
        if (n_piece > 0) {
          _muse_detect_buf.append(buf, n_piece);
        }
        size_t epos = _muse_detect_buf.find("<|eom|>");
        if (epos == string::npos) {
          epos = _muse_detect_buf.find("<|end|>");
        }
        if (epos != string::npos) {
          if (log_is_enabled(LEVEL_DEBUG)) {
            log_write(LEVEL_DEBUG, "muse", "CONTENT(self)->IDLE: end-marker found in detect_buf, suppressed %zu chars",
                      epos);
          }
          _muse_detect_buf.erase(0, epos + 8);
          _muse_state = MUSE_IDLE;
          _muse_recipient.clear();
          _muse_header_buf.clear();
          // Emit any text after the marker
          string rem = _muse_detect_buf;
          _muse_detect_buf.clear();
          return rem;
        }
        return "";
      }
      // Visible content: scan for end marker, emit the rest
      if (n_piece > 0) {
        _muse_detect_buf.append(buf, n_piece);
      }
      size_t epos2 = _muse_detect_buf.find("<|eom|>");
      if (epos2 == string::npos) {
        epos2 = _muse_detect_buf.find("<|end|>");
      }
      if (epos2 != string::npos) {
        string visible = _muse_detect_buf.substr(0, epos2);
        _muse_detect_buf.erase(0, epos2 + 8);
        _muse_state = MUSE_IDLE;
        _muse_recipient.clear();
        _muse_header_buf.clear();
        return visible;
      }
      // No end marker yet — flush what we have (it's all visible)
      string out = _muse_detect_buf;
      _muse_detect_buf.clear();
      return out;
    }
    if (_muse_state == MUSE_IDLE) {
      // Detection buffer: handles markers split across multiple tokens.
      if (n_piece > 0) {
        _muse_detect_buf.append(buf, n_piece);
      }
     size_t mpos = muse_find_marker_static(_muse_detect_buf);
      if (mpos != string::npos) {
        // Determine which marker was found
        int mk_idx = -1;
        for (int i = 0; i < MUSE_NMARKERS; i++) {
          if (_muse_detect_buf.compare(mpos, strlen(MUSE_MARKERS[i]), MUSE_MARKERS[i]) == 0) {
            mk_idx = i;
            break;
          }
        }
        string prefix = _muse_detect_buf.substr(0, mpos);
        if (log_is_enabled(LEVEL_DEBUG)) {
          log_write(LEVEL_DEBUG, "muse", "IDLE detect_buf: found '%s' at %zu, prefix='%s', buf_after='%s'",
                    MUSE_MARKERS[mk_idx], mpos, prefix.c_str(),
                    _muse_detect_buf.substr(mpos + strlen(MUSE_MARKERS[mk_idx])).c_str());
        }
        _muse_detect_buf.erase(0, mpos + strlen(MUSE_MARKERS[mk_idx]));
        if (mk_idx == 0) {  // <|start|>
          _muse_state = MUSE_HEADER;
          _muse_recipient.clear();
          _muse_header_buf = _muse_detect_buf;
          _muse_detect_buf.clear();
        } else if (mk_idx == 1) {  // <|message|>
          _muse_recipient = parse_muse_recipient(_muse_header_buf);
          if (log_is_enabled(LEVEL_DEBUG)) {
            log_write(LEVEL_DEBUG, "muse", "IDLE->CONTENT (split <|message|>): header='%s' recipient='%s'",
                      _muse_header_buf.c_str(), _muse_recipient.c_str());
          }
          _muse_state = MUSE_CONTENT;
          _muse_header_buf.clear();
        } else {  // <|eom|> or <|end|>
          _muse_state = MUSE_IDLE;
          _muse_recipient.clear();
          _muse_header_buf.clear();
        }
        return prefix;
      }
     if (muse_could_be_prefix_static(_muse_detect_buf)) {
        return "";  // keep buffering
      }
      string result = _muse_detect_buf;
      _muse_detect_buf.clear();
      return result;
    }
  }

  string result = token_to_string(iter, tok);
  if (!iter._has_next) {
    // Early termination (stop word / max tokens).
    // The last element in the buffer is always the anchor (not yet in KV);
    // all others are accepted drafts that ARE in KV and must be rolled back.
    const bool is_anchor = _mtp.has_pending && _mtp.buf_empty() && tok == _mtp.anchor;
    int n_unemitted = _mtp.buf_empty() ? 0 : _mtp.buf_size() - 1;
    mtp_rollback_unemitted(n_unemitted);
    _mtp.buf_clear();
    _mtp.has_pending = false;
    if (is_anchor) {
      // The anchor was never decoded into KV; do it now so the
      // conversation continues from a consistent state.
      decode_anchor(tok);
    }
  }
  return result;
}

