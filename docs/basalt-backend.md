# Basalt Backend — Assessment & Integration

**Status:** Implemented (in-process C++ API)
**Hardware:** NVIDIA Blackwell (sm_120) + CUDA 13

## What Is Basalt?

A local LLM inference engine (MIT-licensed) for NVIDIA Blackwell GPUs.
Supports Qwen3.8-Flash-Next, DeepSeek-V4.1-Flash, and Qwen3.8-27B in
`.basalt` format (NVFP4 quantized, not GGUF).

Key facts:
- **In-process C++ API** — `ModelAdapter`, `ModelSession`, `LoadedModel`
- **CMake static libraries** with clear dependency graph
- **Speculative decoding** built-in (MTP, DSpark, DFlash 2) — not tunable
- **Two-tier conversation cache** (RAM + disk) — managed internally
- **No CPU fallback** — Blackwell-only

## Integration Approach

A `Basalt` class implements the `Engine` interface by wrapping
`ModelAdapter` and `ModelSession` directly. See [architecture.md](architecture.md)
for the full interface.

### Method Mapping

| `Engine` method | Basalt implementation |
|----------------|----------------------|
| `load_model()` | `find_adapter(arch)` → `adapter->start(LoadRequest, Started)` |
| `add_message()` | Tokenize via `pretokenizer()`, call `session->prefill_chunk()` |
| `next()` | `session->decode_window(DecodeRequest)`, read `next_token` |
| `reset()` | New `ModelSession` or `save_cells()`/`restore_cells()` |
| `memory_info()` | `LoadedModel::desc()` / `plan()` + session state |
| `set_*` sampling | Store in `DecodeRequest::sampling` struct |
| `add_stop()` | Hali-side (inherited from `ModelIter`) |
| `mtp_*` | No-op (engine-internal drafters) |

## Feature Impact

| Feature | llama.cpp | Basalt |
|---------|-----------|--------|
| Token streaming | ✅ | ✅ |
| All sampling params | ✅ | ✅ |
| Stop sequences | ✅ (hali-side) | ✅ (hali-side) |
| Timing/stats | ✅ | ✅ |
| Memory info | ✅ | ✅ |
| MTP/suffix control | ✅ hali-controlled | ❌ engine-internal |
| Adaptive MTP tuning | ✅ | ❌ |
| Embeddings / RAG | ✅ | ❌ |
| KV cache fine control | ✅ | ⚠️ load-time only |
| Context extension (RoPE) | ✅ | ⚠️ load-time only |
| Vision / Video | ❌ | ✅ |
| Conversation caching | ⚠️ manual | ✅ built-in |
| 1M context | ❌ | ✅ (DeepSeek) |

## CMake Integration

`cmake/engine.cmake` selects backend at configure time:
- **Basalt:** links `basalt_core`, `basalt_kernels`, `basalt_tiers`,
  `basalt_model`, `basalt_spec`, `basalt_grammar`, `basalt_tokenizer`,
  `basalt_qwen4exp_*`, `basalt_models`. Skips `serve_shared`, CLI.
- **Llama:** existing llama.cpp integration.

## Constraints & Risks

| Item | Detail |
|------|--------|
| Hardware | Blackwell-only (sm_120 + CUDA 13) |
| Models | 3 families in `.basalt` format only |
| Build size | ~150+ `.cu` files; initial build is heavy |
| API stability | In-process API is internal; no public contract |
| Maintenance | Pin to specific basalt commit; upstream changes may break |

## Effort Estimate (original)

**Medium–Large (3–4 weeks):**
- CMake integration: 3–4 days
- API wrapping: 3–4 days
- Interface conformance: 2–3 days
- agent.cpp adaptation: 1–2 days
- Build debugging: 3–4 days
- Testing: 3–4 days