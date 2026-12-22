# Engine Abstraction — Design Document

**Status:** Implemented (commit `d013dc8`)
**Date:** 2026-07-11

## Purpose

Decouple `agent.cpp` (and the rest of the core loop) from any specific inference
backend. Before this refactor, `agent.cpp` included `llama_sb.h` directly and
called `Llama` methods. Adding a second backend (Basalt, a native CUDA NVFP4
engine) would have required `#ifdef` guards scattered through the agent loop.

The abstraction introduces an `Engine` base class that both backends implement,
a factory function that selects the backend at runtime, and type aliases that
preserve backward compatibility for existing code.

## Architecture

```
agent.cpp
  │
  ▼
Engine (abstract)          ← src/model/engine.h
  │
  ├── Llama : Engine       ← src/model/llama_sb.h  (llama.cpp backend)
  │
  └── Basalt : Engine      ← src/model/basalt.h    (CUDA NVFP4 backend)

engine_factory.cpp         ← create_engine() → unique_ptr<Engine>
```

`agent.cpp` holds a `std::unique_ptr<Engine>` and never includes a concrete
backend header. All model interaction goes through the `Engine` virtual
interface.

## Key Types

### `Engine` (abstract base)

| Category | Methods |
|---|---|
| Lifecycle | `load_model()`, `reset()`, `last_error()` |
| Sampling config | `set_temperature()`, `set_top_k()`, `set_top_p()`, `set_min_p()`, `set_penalty_*()`, `set_seed()`, `set_max_tokens()`, `set_log_level()` |
| Generation | `add_message(ModelIter&, role, content)`, `next(ModelIter&)` |
| Memory | `memory_info()`, `memory_kv_percent()`, `is_memory_flush()` |
| Model info | `is_gemma_4()`, `is_can_shift()` |
| MTP persistence | `mtp_has_best()`, `mtp_best_*()` |
| **Capability gates** | `supports_rag()`, `supports_mtp_tuning()`, `supports_kv_control()` |

Capability gates default to `false`. Backends override them to `true` when the
feature is available. `agent.cpp` checks these before exposing RAG tools, MTP
tuning, or KV control to the model.

### `ModelIter`

Per-generation iteration state. Holds a back-pointer to its `Engine`, the
current word/tail, timing, repetition count, token count, and stop-word state.
Move-only (no copy). Defined in `engine.h`, constructed in `engine.cpp`.

### `ModelLoad`

Configuration struct passed to `load_model()`. Contains model path, context
size, batch size, GPU layer count, log level, KV cache preset, MTP settings,
suffix drafting settings, and rope scaling parameters. Backend-specific fields
(e.g. MTP, suffix) are simply ignored by backends that don't support them.

### `ModelMemoryInfo`

Returns KV cache usage, VRAM usage, layer distribution, and an advice string
for the UI. Basalt leaves layer fields at 0.

### `KVCachePreset`

Three-level enum: `F16` (max quality), `Balanced`, `Compact` (max savings).
Maps to flash-attention and quantisation settings in the llama backend.

## Backends

### Llama (`llama_sb.h` / `llama_sb.cpp`)

- Inherits from `Engine`, implements all pure virtuals.
- Wraps `llama_context`, `llama_batch`, `llama_memory` from llama.cpp.
- Supports RAG, MTP, suffix drafting, KV control.
- Type aliases preserve old names:
  - `LlamaMemoryInfo = ModelMemoryInfo`
  - `LlamaIter = ModelIter`
  - `LlamaLoad = ModelLoad`

### Basalt (`basalt.h` / `basalt.cpp`)

- Inherits from `Engine`, implements all pure virtuals.
- Native CUDA (sm_120), NVFP4 tensor cores, in-process C++ API.
- Does **not** support RAG, MTP, suffix drafting, or KV control.
- Capability gates return `false` for all three.

## Factory

```cpp
// engine_factory.h
std::unique_ptr<Engine> create_engine();
```

Implementation in `engine_factory.cpp` is selected at **compile time** via
CMake:

```cmake
# cmake/engine.cmake
if(HALI_ENGINE STREQUAL "basalt")
  target_sources(hali PRIVATE src/model/basalt.cpp)
  target_compile_definitions(hali PRIVATE HALI_ENGINE_BASALT)
else()
  target_sources(hali PRIVATE src/model/llama_sb.cpp ...)
  target_compile_definitions(hali PRIVATE HALI_ENGINE_LLAMA)
endif()
```

The factory body uses `#ifdef HALI_ENGINE_BASALT` to return the correct
concrete type. Only one backend is compiled into the binary.

## Build System

- `cmake/engine.cmake` — included at the end of `CMakeLists.txt`.
- `setup.sh --engine=llama|basalt` — initialises the correct git submodule
  and passes `-DHALI_ENGINE=<name>` to CMake.
- Test CMake uses a glob for `src/model/*.cpp`, so new engine files are
  picked up automatically after re-configure.

## Design Decisions

| Decision | Rationale |
|---|---|
| `Engine` is a `struct` with virtuals, not a `class` | Consistent with existing codebase style; all members public |
| Capability gates default to `false` | Safe default: a new backend won't accidentally expose unsupported features |
| `ModelLoad` is a flat struct, not per-backend | Simpler; backends ignore fields they don't use. Avoids a hierarchy of load structs |
| Type aliases (`LlamaIter = ModelIter`) | Zero-cost backward compat; existing code that uses `LlamaIter` still compiles |
| Factory returns `unique_ptr<Engine>` | Ownership is clear; agent owns the engine for its lifetime |
| Compile-time backend selection (not runtime) | Only one backend is linked; no vtable bloat from unused backends |
| `rope_scaling_type` is `int` in `ModelLoad` | Avoids pulling `llama.h` into the abstract interface; 0=none, 1=linear, 2=yarn, 3=longrope |
| `log_level` is `int` in `ModelLoad` | Same reason; avoids `GGML_LOG_LEVEL_*` enum dependency |

## Files

| File | Role |
|---|---|
| `src/model/engine.h` | `Engine` base, `ModelIter`, `ModelLoad`, `ModelMemoryInfo`, `KVCachePreset` |
| `src/model/engine.cpp` | `ModelIter` constructor + move constructor |
| `src/model/engine_factory.h` | `create_engine()` declaration |
| `src/model/engine_factory.cpp` | Factory implementation (compile-time `#ifdef`) |
| `src/model/llama_sb.h` | `Llama : Engine`, type aliases |
| `src/model/llama_sb.cpp` | Llama backend implementation |
| `src/model/basalt.h` | `Basalt : Engine` |
| `src/model/basalt.cpp` | Basalt backend implementation |
| `src/core/agent.h` | Holds `unique_ptr<Engine>`, uses `ModelIter*`, `ModelMemoryInfo` |
| `src/core/agent.cpp` | All model calls go through `engine_->` |
| `src/core/config.h` | No llama includes; `int` rope, numeric log level |
| `cmake/engine.cmake` | Backend selection |
| `setup.sh` | `--engine` flag |

## Known Limitations

- `KnowledgeManager` (`src/core/knowledge.h`) still references `Llama*`
  directly for its embedding model. This is acceptable because RAG is
  llama-specific and gated behind `engine_->supports_rag()`.
- Basalt unit tests are pending (require CUDA 13.0+ / Blackwell GPU).
- The factory is compile-time, not runtime. Switching backends requires a
  rebuild. This is intentional — the two backends have incompatible
  dependencies (llama.cpp vs. native CUDA).