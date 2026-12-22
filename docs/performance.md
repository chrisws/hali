# Performance

## MTP Throughput Tuning

**Target:** ~88 t/s long-context decode, ~154 t/s tool-calling, ~1250 t/s prefill
(Model: Swift-Qwen4-35B-A3B IQ3_S, RTX 5060 Ti 16GB, ~96K context)

### Root Cause: CPU Expert Offload

MoE decode is memory-bandwidth bound. 5060 Ti: 448 GB/s. DDR4: ~50-70 GB/s.
Any expert compute on CPU is 6-9x slower. `moe_cache_cpu_share: 0.8` was
the single largest contributor to the throughput gap.

### Key Settings

| Setting | Value | Reason |
|---------|-------|--------|
| `moe_cache_mib` | 0 | Keep experts in VRAM |
| `moe_cache_cpu_share` | 0.0 | No CPU expert compute |
| `kv_cache_preset` | compact (q4_0) | Halves KV footprint |
| `n_ctx` | 98304 | MTP caps usable context at ~96-100K |
| `n_batch` / `n_ubatch` | 512 / 256 | Prevents OOM from compute buffer |
| `mtp.n_max` | 2 | Ceiling; adaptive width is lower |

### MTP Implementation Notes

- Uses `common_speculative` API (draft → verify → accept → rollback → resync)
- `adapt_p_min()` disabled — `p_min` baked into speculative object at init
- Adaptive `eff_n_max` recomputes every 32 rounds from per-position acceptance
- `n_max` is a ceiling, not the effective width

### Benchmark Result

```
Prompt: 67.1 t/s | Generation: 119.4 t/s
```
(llama-cli, IQ3_S, q4_0 KV, MTP n_max=2, batch 512/128)

## CUDA Graphs

**Status:** Planned
`GGML_CUDA_GRAPHS:BOOL=OFF` means every decode step re-launches all CUDA
kernels individually. Enabling graphs is the single biggest decode win
(estimated 20-40% speedup).

## KV Cache Compaction

**Status:** Planned (detailed design in `plans/13-kv-cache-compaction.md`)

Attention-guided eviction of low-importance old tokens when cache > 85%.
- Lightweight Q@K^T probe (not full attention matrix) — ~1% of forward pass
- Always preserves a recent tail (default 256 tokens)
- Zero overhead below 75% cache usage
- Works with flash attention (no need to disable)
- ~540 lines, ~6 days estimated

## Context Pruning

**Status:** Planned (detailed design in `plans/14-context-pruning.md`)

Proactive, multi-level pruning before KV hits 100%:

| Level | KV Range | Action |
|-------|----------|--------|
| 0 | < 60% | No pruning |
| 1 | 60-75% | Prune old tool results (>5 turns) |
| 2 | 75-85% | Summarize old assistant turns |
| 3 | 85-92% | Keep only system + last 3 turns + SESSION.md |
| 4 | > 92% | OMG — hard clear + SESSION.md (existing, unchanged) |

Mechanism: soft restart (reconstruct conversation with pruned content
replaced by summaries, then `reset_conversation()`).

## Bottleneck Audit Summary

| Priority | Issue | Fix |
|----------|-------|-----|
| 1 | CUDA graphs off | Enable `GGML_CUDA_GRAPHS=ON` |
| 2 | F16 KV cache | Quantise to q8_0/q4_0 |
| 3 | Per-token TUI redraw | Batch updates (50ms or N tokens) |
| 4 | `memory_info()` per tool call | Throttle to 1 Hz |
| 5 | Synchronous `tool_run` | Worker thread |
| 6 | Per-line WebSocket broadcast | 100ms debounce |
| 7 | Duplicate RAG embeddings | Cache per turn |