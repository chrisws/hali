// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// Ngram self-speculative decoding.
// Uses common_speculative with NGRAM_SIMPLE type.
// No separate draft model — patterns are found in the token history.

#include <algorithm>
#include <vector>
#include "llama.h"
#include "llama_sb.h"
#include "logging.h"
#include "common.h"
#include "speculative.h"
#include "sampling.h"

// ---------------------------------------------------------------------------
// Ngram self-speculative: detection & speculative context setup
// ---------------------------------------------------------------------------
void Llama::ngram_spec_init(const LlamaLoad &load) {
  _ngram_spec.enabled = false;
  if (!load.ngram_spec_enabled) {
    return;
  }
  _ngram_spec.ngram    = load.ngram_spec_n;
  _ngram_spec.mgram    = load.ngram_spec_m;
  _ngram_spec.min_hits = load.ngram_spec_min_hits;
  _ngram_spec.n_max    = load.ngram_spec_m;
  _ngram_spec.n_ctx    = load.n_ctx;
  _ngram_spec.n_batch  = load.n_batch;

  _ngram_spec.spec_params.speculative.types = {COMMON_SPECULATIVE_TYPE_NGRAM_SIMPLE};
  _ngram_spec.spec_params.speculative.ngram_simple.size_n    = (uint16_t)load.ngram_spec_n;
  _ngram_spec.spec_params.speculative.ngram_simple.size_m    = (uint16_t)load.ngram_spec_m;
  _ngram_spec.spec_params.speculative.ngram_simple.min_hits  = (uint16_t)load.ngram_spec_min_hits;
  _ngram_spec.spec_params.speculative.draft.ctx_tgt = _ctx;
  _ngram_spec.spec_params.n_batch  = load.n_batch;
  _ngram_spec.spec_params.n_ubatch = load.n_ubatch;
  _ngram_spec.spec_params.n_outputs_max = _ngram_spec.spec_params.n_outputs_max_per_seq = (uint32_t)load.ngram_spec_m + 1;

  _ngram_spec.spec_init = common_speculative_init_from_params(_ngram_spec.spec_params, _model, _ctx);
  if (_ngram_spec.spec_init) {
    _ngram_spec.spec_params.speculative.draft.ctx_dft = _ngram_spec.spec_init->context();
    _ngram_spec.spec.reset(common_speculative_init(_ngram_spec.spec_params.speculative, 1));
    _ngram_spec.enabled = true;
    _ngram_spec.draft_toks.resize(_ngram_spec.n_max + 1);
    _ngram_spec.verify_toks.resize(_ngram_spec.n_max + 1);
    _ngram_spec.verify_pos.resize(_ngram_spec.n_max + 1);

    // create the common_sampler for verify/accept
    {
      const bool greedy = _temperature <= 0.0f;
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
      _ngram_spec.smpl = common_sampler_init(_model, sp);
    }

    if (log_is_enabled(LEVEL_DEBUG)) {
      log_write(LEVEL_DEBUG, "ngram", "HALI: ngram-spec ready: ngram=%d mgram=%d min_hits=%d",
                _ngram_spec.ngram, _ngram_spec.mgram, _ngram_spec.min_hits);
    }
  } else {
    if (log_is_enabled(LEVEL_DEBUG)) {
      log_write(LEVEL_DEBUG, "ngram", "HALI: ngram-spec speculative init failed, continuing without");
    }
  }
}

// ---------------------------------------------------------------------------
// Ngram self-speculative: draft generation
// ---------------------------------------------------------------------------
bool Llama::ngram_spec_draft(vector<llama_token> &draft) {
  if (!_ngram_spec.enabled || !_ngram_spec.spec) {
    return false;
  }
  auto &dp = common_speculative_get_draft_params(_ngram_spec.spec.get(), 0);
  dp.drafting = true;
  dp.n_max = _ngram_spec.n_max;
  dp.pos0 = (llama_pos)_tokens_physically_used;
  dp.id_last = LLAMA_TOKEN_NULL;
  dp.prompt = nullptr;
  dp.result = &_ngram_spec.draft_toks;

  common_speculative_draft(_ngram_spec.spec.get());

  int n = 0;
  for (int i = 0; i < _ngram_spec.n_max; ++i) {
    if (_ngram_spec.draft_toks[i] == LLAMA_TOKEN_NULL) {
      break;
    }
    n++;
  }
  draft.assign(_ngram_spec.draft_toks.data(), _ngram_spec.draft_toks.data() + n);
  return n > 0;
}

// ---------------------------------------------------------------------------
// Ngram self-speculative: one verify/accept round
// ---------------------------------------------------------------------------
bool Llama::ngram_spec_round(llama_token anchor, vector<llama_token> &accepted, llama_token &next) {
  accepted.clear();
  const llama_pos P = (llama_pos)_tokens_physically_used;
  const int room = _ngram_spec.n_ctx - (int)P - 1;
  int limit = std::min({_ngram_spec.n_max, _ngram_spec.n_batch - 1, room});
  if (limit <= 0) {
    return false;
  }

  // ---- 1. generate draft tokens from token history ------------------------
  vector<llama_token> draft;
  if (!ngram_spec_draft(draft) || draft.empty()) {
    return false;
  }
  int k = std::min((int)draft.size(), limit);

  // ---- 2. verify: single target pass over [anchor, d0..d(k-1)] ------------
  {
    const int n = 1 + k;
    for (int i = 0; i < n; ++i) {
      _ngram_spec.verify_toks[i] = (i == 0) ? anchor : draft[i - 1];
      _ngram_spec.verify_pos[i]  = P + i;
    }

    auto * batch = llama_batch_ext_init(_ctx);
    for (int j = 0; j < n; j++) {
      int32_t idx = llama_batch_ext_add_token(batch, 0, _ngram_spec.verify_toks[j]);
      llama_batch_ext_set_pos(batch, idx, &_ngram_spec.verify_pos[j]);
      llama_batch_ext_set_output_logits(batch, idx, 1);
    }

    const int rc = llama_process(_ctx, LLAMA_PROCESS_TYPE_DECODE, batch);
    llama_batch_ext_free(batch);
    if (rc != 0) {
      if (log_is_enabled(LEVEL_DEBUG)) {
        log_write(LEVEL_DEBUG, "ngram", "HALI: ngram-spec: verify decode failed rc=%d (k=%d pos=%d)", rc, k, (int)P);
      }
      llama_memory_seq_rm(llama_get_memory(_ctx), 0, P, -1);
      _ngram_spec.enabled = false;
      return false;
    }
  }

  // ---- 3. sample and accept ------------------------------------------------
  auto ids = common_sampler_sample_and_accept_n(_ngram_spec.smpl, _ctx, draft);

  const int n_acc = (int)ids.size() - 1;  // number of draft tokens accepted
  next = ids.back();

  for (int i = 0; i < n_acc; ++i) {
    accepted.push_back(ids[i]);
  }

  // ---- 4. rollback rejected positions --------------------------------------
  if (n_acc < k) {
    const llama_pos keep_end = P + n_acc + 1;  // [P, keep_end) stays committed
    if (!llama_memory_seq_rm(llama_get_memory(_ctx), 0, keep_end, -1)) {
      if (log_is_enabled(LEVEL_DEBUG)) {
        log_write(LEVEL_DEBUG, "ngram", "HALI: ngram-spec: seq_rm failed, disabling");
      }
      _ngram_spec.enabled = false;
      return false;
    }
  }

  _tokens_physically_used += n_acc + 1;

  if (log_is_enabled(LEVEL_DEBUG)) {
    log_write(LEVEL_DEBUG, "ngram", "HALI: ngram-spec: drafted=%d accepted=%d", k, n_acc);
  }
  return true;
}