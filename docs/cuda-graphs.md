# CUDA Graphs

> Source: `plans/07-cuda-graphs.md`

## Goal

Enable CUDA graph capture for the decode loop to eliminate per-kernel
launch overhead, boosting t/s by an estimated 10-30% on CUDA backends.

## Context

- Strata's `src/core/session.cpp` captures CUDA graphs (`SessionGraphs`,
  `TokenGraph`) for the decode path. This eliminates the CPU→GPU kernel
  launch round-trip for every layer, which is significant at batch size 1.
- llama.cpp supports CUDA graphs via the `cuda_graph` field in
  `llama_context_params` (or the `LLAMA_CUDA_GRAPH` env var).
- Hali's `HaliConfig` has no CUDA graph option. `LlamaLoad` doesn't pass
  one through.
- Biggest win for smaller models (≤14B) where kernel launch overhead is a
  larger fraction of total decode time.

## Changes

### 1. `src/core/config.h` — add config field
```cpp
bool cuda_graph_ = false;  // enable CUDA graph capture for decode
```

### 2. `src/core/config.cpp` — read/write the setting
- Add `cuda_graph` to the JSON settings load/save.
- Default: `false` (opt-in, since it uses extra VRAM for graph buffers).

### 3. `src/engine/llama/llama_sb.h` — add to `LlamaLoad`
```cpp
bool cuda_graph = false;
```

### 4. `src/engine/llama/llama_sb.cpp` — pass to llama context
- In the context creation path, set:
  ```cpp
  params.cuda_graph = load.cuda_graph;
  ```
- Log when enabled: `"HALI: CUDA graphs enabled"`.

### 5. `src/core/agent.cpp` — pass through in `setup_model()`
```cpp
load.cuda_graph = cfg_.cuda_graph_;
```

### 6. `src/core/config.h` — `introspect()` output
- Add `cuda_graph` to the introspect output so the user can verify it's on.

## Caveats

- CUDA graphs use extra VRAM (one graph per batch size). If VRAM is tight,
  this may cause OOM. The user should be able to toggle it off.
- llama.cpp captures graphs for a set of batch sizes (typically 1, 2, 4, 8).
  Hali's decode is always batch size 1 (single token), so only the size-1
  graph matters. MTP verify batches (size 2-4) may or may not benefit
  depending on llama.cpp's graph capture range.
- Not available on all backends (CUDA only, not Metal/CPU).

## Tests

- Manual: enable `cuda_graph: true` in config, load a model, compare t/s
  with and without.
- Verify no OOM on a model that fits tightly in VRAM.
- Verify MTP still works with CUDA graphs enabled.

## Effort
~30 minutes. Config plumbing only.

## References
- `forks/Strata/src/core/session.cpp` — CUDA graph capture pattern
- `src/core/config.h` — config struct
- `src/engine/llama/llama_sb.h` — LlamaLoad
- `src/engine/llama/llama_sb.cpp` — context creation
- llama.cpp docs: CUDA graph support