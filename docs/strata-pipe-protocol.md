# StrataEngine Pipe-Based Connector

## Status: MVP Complete

## Overview
Replace direct basalt linking with a pipe-based connector. Hali spawns a Strata
inference binary as a child process and communicates via a line protocol over
stdin/stdout. Tokenization happens on the Hali side via PackBpeCodec.

## Files Created

| File | Purpose |
|---|---|
| `src/engine/strata/strata_pipe.h` | Child process pipe wrapper |
| `src/engine/strata/strata_pipe.cpp` | POSIX pipe/fork/exec, poll-based I/O |
| `src/engine/strata/strata_engine.h` | `StrataEngine : public Engine` |
| `src/engine/strata/strata_engine.cpp` | Line protocol implementation |
| `cmake/strata.cmake` | CMake module for Strata engine |
| `tests/src/strata_pipe_test.cpp` | 10 unit tests (mock: `/bin/cat`) |

## Files Modified

| File | Change |
|---|---|
| `src/engine/engine_factory.cpp` | Compile-time engine selection |
| `CMakeLists.txt` | `HALI_ENGINE` cache: `llama` \| `strata` |
| `tests/CMakeLists.txt` | Strata pipe sources + test file |
| `tests/src/main.cpp` | `strata_pipe` test registered |

## Protocol

```
child → INFO <json>          model metadata
child → READY                model loaded
us    → GEN <max> [params] <id,id,...>
child → PP <stats>           prompt processing done
child → T <id>               per-token output
child → DONE <stats>         generation complete
us    → STOP                 abort generation
us    → QUIT                 shut down
```

## Build

```bash
# Default (llama):
cmake -B build

# Strata engine:
cmake -B build -DHALI_ENGINE=strata -DSTRATA_DIR=/path/to/Strata
```

## Post-MVP Gaps

- [ ] **PackBpeCodec** — needs `engine/Strata` checkout for `pack_bpe_codec.hpp`
- [ ] **Chat template** — Jinja → C++ for role/turn token framing
- [ ] **Process monitoring** — health checks, auto-restart on child crash
- [ ] **Binary selection** — config for `strata-hy4` / `strata-inkling` / `strata-ling32`
- [ ] **Memory reporting** — protocol extension for KV/VRAM stats from child
- [ ] **`load_model()` command construction** — `ModelLoad` → full command line
- [ ] **Build verification** — compile + run tests once Strata source tree



