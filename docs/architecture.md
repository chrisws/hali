# Architecture — Engine Abstraction

**Status:** Implemented

## Overview

Hali's inference layer is decoupled from any specific backend via an
`Engine` abstract base class. The agent loop (`agent.cpp`) holds a
`std::unique_ptr<Engine>` and never includes a concrete backend header.

```
agent.cpp
  │
  ▼
Engine (abstract)              ← src/engine/engine.h
  │
  ├── Llama : Engine           ← src/engine/llama/llama_sb.h  (llama.cpp backend)
  ├── WebEngine : Engine       ← src/engine/web/web_engine.h  (OpenAI-compatible HTTP)
  └── BasaltEngine : Engine    ← src/engine/basalt/basalt_engine.h  (Basalt connector)

engine_factory.cpp             ← create_engine(), create_web_engine(), create_basalt_engine()
```

## Key Types

### `Engine` (abstract base)

| Category | Methods |
|----------|---------|
| Lifecycle | `load_model()`, `reset()`, `last_error()` |
| Configuration | `add_stop()`, `set_max_tokens()`, `set_temperature()`, `set_top_k()`, `set_top_p()`, `set_min_p()`, `set_penalty_*()`, `set_seed()`, `set_log_level()` |
| Generation | `add_message(ModelIter&, role, content)`, `next(ModelIter&)` |
| Memory | `memory_info()`, `memory_kv_percent()`, `is_memory_flush()` |
| Model info | `is_gemma_4()`, `is_can_shift()`, `get_gguf_tensors()` |
| MTP | `mtp_has_best()`, `mtp_best_*()` |
| Capability gates | `supports_rag()`, `supports_mtp_tuning()`, `supports_kv_control()` |
| RAG / embedding | `load_embedding_model()`, `get_embed_dim()`, `embed_text()`, `rag_retrieve()`, `rag_retrieve_multi()`, `rag_index()`, `rag_index_prose()` |

Capability gates default to `false`. Backends override to `true` when the
feature is available. `agent.cpp` checks these before exposing features.

### `ModelIter`

Per-generation iteration state. Holds a back-pointer to its `Engine`,
current word/tail, timing, repetition count, token count, and stop-word
state. Move-only.

### `ModelLoad`

Flat configuration struct passed to `load_model()`. Contains model path,
context size, batch size, GPU layer count, log level, KV cache preset,
MTP settings, suffix drafting, and rope scaling. Backend-specific fields
are ignored by backends that don't support them.

### `KVCachePreset`

Three-level enum: `F16` (max quality), `Balanced` (Q8_0), `Compact` (Q4_0).

## Backends

### Llama (`llama_sb.h` / `llama_sb.cpp`)

- Wraps `llama_context`, `llama_batch`, `llama_memory` from llama.cpp.
- Supports RAG, MTP, suffix drafting, KV control.
- Type aliases preserve backward compatibility:
  - `LlamaMemoryInfo = ModelMemoryInfo`
  - `LlamaIter = ModelIter`
  - `LlamaLoad = ModelLoad`

### WebEngine (`web_engine.h` / `web_engine.cpp`)

- Remote OpenAI-compatible HTTP endpoint (e.g. vLLM, Ollama, llama.cpp server).
- Configured via `WebConfig` (host, port, API key, model name).
- Does **not** support RAG, MTP, suffix drafting, or KV control.
- Always compiled; selected at runtime via config.

### BasaltEngine (`basalt_engine.h` / `basalt_engine.cpp`)

- Connector to an external Basalt inference service (NVFP4 tensor cores).
- Configured via `BasaltConfig` (host, port, model path).
- Does **not** support RAG, MTP, suffix drafting, or KV control.
- Optional at build time (`-DHALI_BASALT=ON`).
- See [basalt-backend.md](basalt-backend.md) for full assessment.

## Factory

```cpp
std::unique_ptr<Engine> create_engine();                    // default: Llama
std::unique_ptr<Engine> create_web_engine(const WebConfig&); // remote HTTP
std::unique_ptr<Engine> create_basalt_engine(const BasaltConfig&); // Basalt connector
```

All three are declared in `engine_factory.h`. The default `create_engine()`
always returns a `Llama` instance. Web and Basalt engines are created
separately when configured.

## Build System

- `CMakeLists.txt` — engine sources globbed from `src/engine/`, subdirectories
  for `basalt/`, `llama/`, `web/`
- `-DHALI_BASALT=ON` — enables the Basalt connector (optional)
- `cmake/llama.cmake` — llama.cpp subproject setup
- `cmake/basalt.cmake` — Basalt connector setup
- Test CMake uses globs for `src/engine/*.cpp` and subdirectories

## Design Decisions

| Decision | Rationale |
|----------|-----------|
| `Engine` is a `struct` with virtuals | Consistent with codebase style |
| Capability gates default to `false` | Safe default for new backends |
| `ModelLoad` is a flat struct | Simpler; backends ignore unused fields |
| Type aliases (`LlamaIter = ModelIter`) | Zero-cost backward compat |
| Factory returns `unique_ptr<Engine>` | Clear ownership |
| Runtime engine selection | Multiple backends can coexist in one binary |
| `rope_scaling_type` is `int` | Avoids pulling `llama.h` into abstract interface |
| RAG methods on `Engine` with no-op defaults | Keeps RAG interface unified; gated by `supports_rag()` |

## Files

| File | Role |
|------|------|
| `src/engine/engine.h` | `Engine` base, `ModelIter`, `ModelLoad`, `ModelMemoryInfo`, `KVCachePreset` |
| `src/engine/engine.cpp` | `ModelIter` constructor + move constructor |
| `src/engine/engine_factory.h/cpp` | Factory (three create functions) |
| `src/engine/llama/llama_sb.h/cpp` | Llama backend |
| `src/engine/web/web_engine.h/cpp` | Web (HTTP) backend |
| `src/engine/basalt/basalt_engine.h/cpp` | Basalt connector backend |
| `src/core/agent.h/cpp` | Holds `unique_ptr<Engine>` |
| `CMakeLists.txt` | Engine source globs + optional Basalt |

## Known Limitations

- `KnowledgeManager` still references `Llama*` directly for embeddings
  (acceptable — RAG is llama-specific, gated behind `supports_rag()`).
- Basalt unit tests pending (require a running Basalt service).
- Web engine has no local model introspection (no `get_gguf_tensors`).