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


## MVP start up errors

```
▏timeout waiting for INFO:
 ✨ ▏Model failed to load
```

at the bottom

```
strata_pipe: execvp(/home/chrisws/models/Swift-1.5-Qwen3.8-27B-GSQ-RCO-IQ3_S-mtp.gguf) failed: Permission denied
```

note: strata build folder is `build-strata/`

## build issue

```
➤ cmake -DHALI_ENGINE=strata -DSTRATA_DIR=/home/chrisws/src/hali/engine/Strata ..
-- Generated skills_generated.h with 9 skills
CMake Warning at cmake/strata.cmake:37 (message):
  Strata binary not found at
  /home/chrisws/src/hali/engine/Strata/build-strata/strata-hy4.  Set
  -DSTRATA_BINARY=<path> to the built binary.
Call Stack (most recent call first):
  CMakeLists.txt:199 (include)


-- hali engine: Strata (pipe-based, /home/chrisws/src/hali/engine/Strata)
--   binary: /home/chrisws/src/hali/engine/Strata/build-strata/strata-hy4
-- Configuring done (0.1s)
-- Generating done (0.0s)
-- Build files have been written to: /home/chrisws/src/hali/build-strata
```

- there's no strata-hy4 but there are other possible candidate files

```
cmake -B build-strata -DHALI_ENGINE=strata -DSTRATA_DIR=/home/chrisws/src/hali/engine/Strata -DSTRATA_BINARY=/actual/path/to/strata-hy4 ..
```
