# KV Cache Compaction

> Source: `plans/13-kv-cache-compaction.md`

## Summary

When the KV cache approaches capacity, evict low-importance old tokens
based on attention scores, while always preserving a recent tail. This
extends effective context beyond `n_ctx` without a second model.

Inspired by `forks/prime-agent/crates/pa-core/src/session_engine/compaction.rs`
which summarizes old conversation turns to stay within a context budget.
Here we do the equivalent at the KV cache level: evict old KV entries
that the model is no longer attending to.

### Why this matters

- **Today:** When the KV cache fills up, `find_slot()` fails and the
  caller must hard-truncate — dropping the oldest tokens regardless of
  whether the model still needs them. A key fact on line 1 of a 50K-token
  document is lost the moment the cache wraps.
- **With compaction:** The cache evicts only the tokens the model has
  stopped attending to. A rarely-referenced boilerplate paragraph is
  dropped; a frequently-attended entity name is kept. Effective context
  quality improves without increasing `n_ctx` or VRAM.
- **Concrete advantage:** A 32K cache with compaction can handle a 40K+
  token document with quality close to a 40K cache, because the 8K
  evicted tokens are the ones the model barely looks at. Without
  compaction, the same 32K cache hard-truncates and loses the first
  8K tokens — which may include the document's thesis, definitions,
  or critical context.

---

## Problem

- `n_ctx` is fixed at model load time. When the cache fills up,
  `find_slot()` fails and the caller must drop old tokens (hard truncation).
- Hard truncation loses all information from the evicted region, even
  tokens that the model still attends to (e.g. a key fact mentioned
  early in a long document).
- SWA (`n_swa`) helps but is a fixed window — it cannot adapt to
  which old tokens actually matter.
- There is no mechanism to preferentially keep important old tokens
  over unimportant ones.

## Goal

- Replace hard truncation with **attention-guided eviction**:
  evict old KV cells that receive the least attention from recent tokens.
- Always preserve a configurable recent tail (default: last 256 tokens).
- Trigger compaction when cache usage exceeds a threshold (default: 85%).
- Zero overhead when compaction is not triggered.
- Works with flash attention (the default GPU path).

---

## Architecture

### New data: per-cell attention importance

Each KV cell accumulates an **importance score** — a measure of how much
the recent tokens attend to it.

```
// in llama-kv-cells.h, extend llama_kv_cell_ext:
struct llama_kv_cell_ext {
    llama_pos x = 0;
    llama_pos y = 0;
    llama_token tok = LLAMA_TOKEN_NULL;
    float attn_importance = 0.0f;  // NEW: attention importance score
};
```

The score is **reset each forward pass** and **re-accumulated** from a
lightweight attention probe (see Phase 1). This gives us a per-pass
snapshot of "which old tokens did the recent tokens look at?"

### New method: `llama_kv_cache::compact()`

```
// in llama-kv-cache.h
struct compact_params {
    uint32_t tail_size    = 256;   // always keep the last N tokens
    float    threshold    = 0.85f; // trigger when used/total > threshold
    uint32_t evict_count  = 0;     // 0 = evict just enough to get below threshold
};

// Evict low-importance old cells. Returns number of cells evicted.
uint32_t compact(const compact_params & params);
```

### Call site

`compact()` is called from the application layer (or from
`llama_context::decode()` after a successful pass) when:
1. `cache.used / cache.total > threshold`
2. At least `tail_size` tokens are in the cache
3. Importance scores are available

This is analogous to prime-agent's compaction trigger:
`if context_entries > max_context_entries { find_cut_point(); summarize(); }`

---

## Phase 1: Attention Score Capture

### The flash attention problem

**Investigated:** `llama-graph.cpp` lines 2883–2907.

The attention computation has two paths:

```
// line 2883
const bool use_flash_attn = cparams.flash_attn && kq_b == nullptr;
if (use_flash_attn) {
    // line 2900: fused kernel — Q@K^T, softmax, @V in tiles
    cur = ggml_flash_attn_ext(ctx0, q, k, v, kq_mask, kq_scale, ...);
    // NO intermediate attention matrix exists in memory
} else {
    // line 2928: standard path — attention matrix IS materialized
    kq = ggml_mul_mat(ctx0, k, q);           // [n_kv, n_q, n_head]
    // ... optional softcapping, bias ...
    kq = ggml_soft_max_ext(ctx0, kq, kq_mask, kq_scale, ...);  // line 2962
    kqv = ggml_mul_mat(ctx0, v, kq);         // line 2972
}
```

**With flash attention (the default for GPU), the attention matrix is
never materialized.** The fused kernel processes Q@K^T → softmax → @V
in tiles, discarding the intermediate scores. We cannot read them.

### Solution: lightweight attention probe

Instead of reading the attention matrix from the forward pass, compute a
**probe** after the pass using tensors already in memory:

1. **Capture the Q vector** for the last query token from the forward
   pass. The Q tensor is an intermediate in the compute graph
   (`ggml_mul_mat(ctx0, wq, cur)` in the attention projection). It has
   shape `[n_embd_head_k, n_head_k, 1]` for a single token — a few KB.
   Store a pointer to it (or copy it) when compaction is armed.

2. **Compute Q @ K^T** against the cached K vectors. The K tensor is
   already in the KV cache (`kv.layers[il].k`). This is a
   vector-matrix multiply: O(n_kv × n_head × d_head) per layer.
   For 32K context, 32 heads, 128 dim: ~128M multiply-adds per layer.
   Fast — microseconds on GPU, low milliseconds on CPU.

3. **Apply softmax** to get the attention distribution over KV positions.

4. **Aggregate across heads and layers:** sum the softmax outputs over
   all heads and all layers to get a single importance scalar per KV
   position. Scatter into `cells.ext[i].attn_importance`.

**Cost:** One extra vector-matrix multiply per layer. Negligible compared
to the full forward pass (which does n_layers × (Q@K^T + @V + FFN)).
The probe is ~1% of a full forward pass cost.

**When to run the probe:** Only when the cache is above a "pre-threshold"
(e.g. 75%), so we have fresh importance scores ready when compaction
triggers at 85%. This avoids running the probe every single token.

### Implementation details

**Files to modify:**
- `src/llama-kv-cells.h` — add `attn_importance` field to `llama_kv_cell_ext`
- `src/llama-kv-cache.h` — add `probe_attention()` method declaration
- `src/llama-kv-cache.cpp` — implement `probe_attention()`:
  - Extract Q from the last forward pass (stored in a member variable)
  - For each layer: `scores = softmax(Q @ K^T / sqrt(d_head))`
  - Aggregate: `importance[i] += sum_over_heads(scores[i, :])`
  - Write to `cells.ext[i].attn_importance`
- `src/llama-graph.cpp` — capture Q tensor pointer after attention projection
  (one line: `kv->set_last_q(q)`)
- `src/llama-kv-cache.cpp` — reset `attn_importance` in `init_batch()`

**Advantage over disabling flash attention:**
- No change to the hot path — flash attention stays enabled
- The probe is ~1% of forward pass cost, not 100%
- Works on both CPU and GPU backends
- No need for a separate "compaction pass"

---

## Phase 2: Compaction Policy

### Investigated: existing eviction primitives

**`llama_kv_cells::rm(uint32_t i)`** (llama-kv-cells.h):
- Clears `pos[i]`, `ext[i]`, `seq[i]`, `shift[i]`
- Removes `i` from `used` set
- Removes `i` from all `seq_pos[s]` sets
- The K/V data in the ring buffer slot is now orphaned (overwritten on next use)

**`llama_kv_cache::find_slot()`** (llama-kv-cache.cpp):
- Searches for contiguous free slots starting from `v_heads[stream]`
- Falls back to per-token slot assignment when contiguous is not found
- **Already handles scattered free slots** — compaction creates scattered
  free slots, but `find_slot()` copes

**`llama_kv_cache::seq_rm(seq_id, p0, p1)`** (llama-kv-cache.cpp):
- Removes a position range from a sequence
- Calls `cells.seq_rm(i, seq_id)` for each cell in range
- Not directly used by compaction (we use `cells.rm()` for full eviction)

### Algorithm

```
compact(params):
    used  = cells.get_used()
    total = cells.size()
    if used / total < params.threshold:
        return 0

    // 1. Identify the recent tail boundary
    p_max = seq_pos_max(seq_id)
    tail_min_pos = p_max - params.tail_size + 1

    // 2. Collect eviction candidates: used cells with pos < tail_min_pos
    candidates = []
    for i in cells.used:
        if cells.pos[i] < tail_min_pos:
            candidates.push({i, cells.ext[i].attn_importance})

    if candidates.empty():
        return 0  // everything is in the tail; cannot compact

    // 3. Sort by importance ascending (least important first)
    sort(candidates, by importance asc)

    // 4. Determine eviction count
    target_used = (uint32_t)(total * params.threshold)
    n_evict = min(used - target_used, candidates.size())

    // 5. Evict
    for j in 0..n_evict:
        cells.rm(candidates[j].index)

    return n_evict
```

### Key invariants

- **Tail cells are never evicted** — `pos < tail_min_pos` guard
- **Zero-importance cells evicted first** — they were never attended to
- **Ring buffer `v_heads` unaffected** — it wraps independently
- **`seq_pos[seq]` updated automatically** — `cells.rm()` handles it
- **K/V data orphaned safely** — ring buffer slot is reused by `find_slot()`
- **RoPE positions preserved** — remaining cells keep their original
  `pos` values; RoPE is position-based, not index-based

### Edge cases

| Case | Handling |
|---|---|
| All cells in tail | `candidates` empty → return 0 |
| `used < threshold` | Early return 0 |
| Single cell in cache | `candidates` empty → return 0 |
| Multi-sequence cache | Compact per-sequence; only evict cells
  that belong exclusively to the compacted sequence (`seq_count(i) == 1`) |
| Cell shared by 2 sequences | Skip — evicting would break the other sequence |

### Files to modify
- `src/llama-kv-cache.h` — add `compact_params`, `compact()` declaration
- `src/llama-kv-cache.cpp` — implement `compact()`

### Advantage

- **Selective eviction vs. hard truncation:** Hard truncation drops the
  oldest N tokens. Compaction drops the N *least-attended* old tokens.
  In a 32K cache handling a 40K document, hard truncation loses the
  first 8K tokens (which may include the thesis). Compaction loses 8K
  tokens that the model barely looks at (boilerplate, repeated
  formatting), preserving the important early content.
- **Adaptive:** The eviction set changes as the conversation evolves.
  A token that was important 100 steps ago but isn't attended to now
  becomes a candidate. A token that was unimportant but becomes relevant
  (e.g. a callback reference) is preserved.

---

## Phase 3: Integration into the Inference Loop

### Investigated: decode flow

**`llama_context::decode()`** (llama-context.cpp line 1821):

```
1821: int llama_context::decode(const llama_batch_ext & batch_inp) {
         ...
1922:     llama_memory_context_ptr mctx;
1925:     mctx = memory->init_batch(*balloc, cparams.n_ubatch, embd_all);
         ...
1982:     const auto & ubatch = mctx->get_ubatch();
         ...
2002:     const auto * res = process_ubatch(ubatch, ..., mctx.get(), status);
         ...
     }  // end ubatch loop
```

The `init_update()` path (line 955) handles pending shifts/copies:
```
955:  const auto mctx = memory->init_update(this, optimize);
```

### Integration point

Call `compact()` **after the ubatch loop completes** in `decode()`,
before returning. This ensures:
- The forward pass has completed (importance scores are fresh)
- All KV writes for the current batch are applied
- The next `decode()` call sees a compacted cache

```
// in llama_context::decode(), after the ubatch loop:
if (cparams.kv_compact_enable) {
    auto & kv = static_cast<llama_kv_cache &>(*memory);
    kv.compact(cparams.kv_compact_params);
}
```

### Params

New fields in `llama_cparams` (src/llama-cparams.h):
```
struct llama_cparams {
    // ... existing fields ...

    // KV cache compaction
    bool     kv_compact_enable    = false;
    uint32_t kv_compact_tail      = 256;
    float    kv_compact_threshold = 0.85f;
};
```

Wired through `llama_context` construction in `src/llama.cpp`.

### Probe scheduling

The attention probe (Phase 1) runs when cache usage exceeds a
**pre-threshold** (e.g. 75%), not every token:

```
// in decode(), before the compact() call:
if (cparams.kv_compact_enable) {
    auto & kv = static_cast<llama_kv_cache &>(*memory);
    if (kv.get_used_fraction() > 0.75f) {
        kv.probe_attention();  // lightweight Q@K^T probe
    }
    kv.compact(cparams.kv_compact_params);
}
```

This means the probe runs every ~1K tokens in a 32K cache (from 75% to
85% is 1K tokens), not every single token.

### Files to modify
- `src/llama-cparams.h` — add compaction params
- `src/llama-context.cpp` — call `probe_attention()` + `compact()` after ubatch loop
- `src/llama.cpp` — wire params through context creation

### Advantage

- **Zero overhead when not needed:** Below 75% cache usage, no probe,
  no compaction. The inference loop is untouched.
- **Amortized cost:** The probe runs every ~1K tokens, not every token.
  At 120 tok/s, that's one probe per ~8ms — negligible.
- **Transparent to the application:** No API change. The application
  sets `kv_compact_enable = true` in `llama_cparams` and the rest
  happens automatically.

---

## Phase 4: State Save/Restore Compatibility

### Investigated: state I/O

**`state_write()`** (llama-kv-cache.cpp):
- Iterates `cells.used` to find which cells have data
- Writes K/V data for each used cell, grouped by contiguous ranges
- Evicted cells are simply absent from `used` → not written → correct

**`state_read()`** (llama-kv-cache.cpp):
- Restores cells into the ring buffer at the positions specified in the
  saved metadata
- Calls `cells.set()` which updates `pos`, `ext`, `seq`, `used`
- `attn_importance` is part of `ext` but is **transient** (per-pass)
- Must be zeroed on restore

**`llama_kv_cell_ext::reset()`** (llama-kv-cells.h):
```
void reset() {
    *this = llama_kv_cell_ext{};  // zero-initializes all fields
}
```
Adding `attn_importance` to the struct means `reset()` automatically
zeros it. No change needed.

### What needs to change

1. **`llama_kv_cell_ext` serialization:** If `ext` is saved to disk
   (for state files), `attn_importance` would be saved too. This is
   harmless (it's zeroed on load) but wastes 4 bytes per cell. For a
   32K cache: 128KB extra in the state file. Acceptable.

   **Alternative:** Exclude `attn_importance` from serialization by
   saving only `x`, `y`, `tok` explicitly. Requires changing the
   `state_write_data` / `state_read_data` paths. More work, saves 128KB.
   **Recommendation:** Save it (simpler, 128KB is negligible).

2. **`reset()` already handles it:** The aggregate initialization
   `llama_kv_cell_ext{}` zeros all fields including the new one.

3. **No changes to `state_write_meta` / `state_read_meta`:** These
   operate on `pos` and `seq`, not `ext`. Unaffected.

### Files to modify
- `src/llama-kv-cells.h` — add field (reset() handles it automatically)
- No other changes needed

### Advantage

- **Drop-in compatible:** Existing state files load correctly. New
  state files are slightly larger (4 bytes/cell) but load the same.
- **No migration needed:** Old state files (without `attn_importance`)
  load with the field defaulting to 0.0f. The first probe pass
  repopulates it.

---

## Phase 5: Testing

### Investigated: existing test patterns

Tests live in `llama.cpp/tests/`. The KV cache test file is
`tests/test-kv-cache.cpp` (or similar). Tests use the `llama_model`
and `llama_context` APIs directly.

### Unit tests

New file: `tests/test-kv-compact.cpp`

| # | Test | What it verifies |
|---|---|---|
| 1 | **Fill and compact** | Fill cache to > threshold, set known importance values, call `compact()`. Verify: tail cells preserved, evicted cells are lowest-importance, `used` drops below threshold, `seq_pos_min` advances |
| 2 | **Importance ordering** | Set importance = {0, 3, 1, 4, 2} for 5 old cells. Verify eviction order: 0, 1, 2 (ascending) |
| 3 | **No-op below threshold** | Fill to < threshold, call `compact()`. Verify 0 cells evicted |
| 4 | **All cells in tail** | Set `tail_size` > total cells. Call `compact()`. Verify 0 cells evicted, no crash |
| 5 | **Zero-importance priority** | Mix of zero and non-zero importance. Verify zeros evicted first |
| 6 | **State round-trip** | Compact, `state_write()`, `state_read()`. Verify cache consistent, `attn_importance` is 0 after load |
| 7 | **Multi-sequence isolation** | Two sequences share cache. Compact sequence A. Verify sequence B cells untouched |
| 8 | **Shared cell protection** | Cell shared by 2 sequences. Verify it is NOT evicted |
| 9 | **Probe correctness** | Set known Q and K values. Run `probe_attention()`. Verify `attn_importance` matches expected softmax(Q@K^T) |
| 10 | **Repeated compaction** | Compact, add new tokens, compact again. Verify cache remains consistent |

### Integration test

| # | Test | What it verifies |
|---|---|---|
| 11 | **Long-context generation** | Load a 4K model, set `n_ctx=4096`, `kv_compact_enable=true`. Feed an 8K token prompt. Verify: generation completes (no `find_slot()` failure), output is coherent, no memory leaks |
| 12 | **Quality comparison** | Same 8K prompt with and without compaction. Compare perplexity on a held-out continuation. Compaction perplexity should be within 10% of full-context perplexity |

### Test infrastructure

- Use a small test model (e.g. `tinyllama` or a 1-layer test model)
  to keep test runtime short
- Set `n_ctx` small (e.g. 64) to trigger compaction quickly
- Use `kv_compact_tail = 16` and `kv_compact_threshold = 0.75f`
  for fast triggering

### Advantage

- **Catches regressions early:** The multi-sequence and shared-cell
  tests prevent the most dangerous bug class (evicting a cell that
  another sequence needs)
- **Quality gate:** The perplexity comparison (test 12) ensures
  compaction doesn't silently degrade output quality
- **Fast iteration:** Small model + small `n_ctx` means tests run in
  seconds, not minutes

---

## What this does NOT do

- **No second model.** Importance scores come from the model's own
  attention weights via a lightweight probe. No extra VRAM, no extra
  model load.
- **No summarization.** Evicted tokens are gone. The model continues
  with the remaining context. This is lossy compression, not lossless.
  (prime-agent's compaction summarizes with a small model; we evict.)
- **No per-layer differentiation.** All layers contribute to the
  aggregate importance score. A future enhancement could use
  per-layer importance, but the aggregate is a good first approximation.
- **No interaction with SWA.** If `n_swa > 0`, the SWA window already
  limits attention to recent tokens. Compaction is most useful when
  `n_swa == 0` (full attention) and the cache is large. Add a guard:
  skip compaction when `n_swa > 0`.

## Risks and mitigations

| Risk | Mitigation |
|---|---|
| Evicting a cell a future token needs | Tail is always preserved. Importance is from the most recent probe, so cells that matter "now" are kept. A cell important 100 tokens ago but not in the last probe is a candidate — this is the intended tradeoff. |
| Importance is noisy (single probe) | Use EMA: `importance = 0.9 * old + 0.1 * new`. One float multiply per cell per probe. Probes run every ~1K tokens, so the EMA converges quickly. |
| Extra memory for `attn_importance` | One float per cell. 32K cache: 128KB. Negligible. |
| Flash attention doesn't expose attention matrix | Solved by the lightweight Q@K^T probe (Phase 1). No need to disable flash attention. |
| Scattered free slots after compaction | `find_slot()` already handles non-contiguous allocation. Verified in code. |
| RoPE position inconsistency | Evicted cells are removed; remaining cells keep original positions. RoPE is position-based, not index-based. No re-encoding needed. |
| Probe cost on CPU | O(n_kv × n_head × d_head) per layer. For 32K/32/128: ~128M MACs per layer. On a 4GHz CPU: ~30ms per layer, ~1s for 32 layers. Acceptable for a probe that runs every ~1K tokens. On GPU: microseconds. |

## Open questions

1. **EMA vs. single-pass:** Start with single-pass (simpler). Add EMA
   if quality comparisons show instability. The EMA coefficient (0.9)
   should be tunable.

2. **Probe frequency:** 75% pre-threshold means the probe runs every
   ~1K tokens in a 32K cache. Is this enough? If importance changes
   rapidly (e.g. topic shift), a more frequent probe (every 256 tokens)
   might be needed. Make the pre-threshold configurable.

3. **Per-layer importance:** Different layers attend to different tokens.
   A per-layer importance vector would be more accurate but costs
   `n_layers` floats per cell (32 × 4B = 128B per cell for a 32-layer
   model). Start with aggregate; measure quality impact before adding.

4. **Interaction with `seq_div` (cache reuse):** If the cache is being
   reused via `seq_div` (position compression), compaction should be
   disabled for that sequence. Add a guard: skip cells with `shift != 0`.

5. **Multi-head aggregation:** Sum over heads vs. max over heads.
   Sum is simpler and weights all heads equally. Max head is more
   robust to a single dominant head but can be noisy. Start with sum.

## Estimated effort

| Phase | Files | Est. lines | Effort | Key risk |
|---|---|---|---|---|
| 1: Attention probe | 4 | ~120 | 2 days | Flash attention workaround; probe correctness |
| 2: Compaction policy | 2 | ~120 | 1 day | Multi-sequence edge cases |
| 3: Integration | 3 | ~40 | half day | Probe scheduling; param wiring |
| 4: State compat | 1 | ~10 | half day | Minimal — reset() handles it |
| 5: Tests | 1 | ~250 | 2 days | Quality comparison setup |
| **Total** | **~11** | **~540** | **~6 days** | |