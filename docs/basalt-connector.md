# Plan A: native Basalt connector at `src/engine/basalt/`

Port the strata pipe+engine skeleton, swap in Basalt's own CPU-only
tokenizer, then build the chat-template layer. No HTTP, no CUDA in Hali.

## Key Design Decisions

1. **No git submodule** - Assume basalt is cloned separately to `engine/basalt`
2. **cmake/basalt.cmake** - Validates basalt tree exists, pulls in required libs
3. **BASALT.md** - Setup instructions for users
4. **Tests are self-standing** - Don't require basalt cloned (test hali's integration code)
5. **No llama.cpp dependency** - Basalt uses its own CPU-only tokenizer
6. **Build-time option** - `-DHALI_BASALT=ON` to enable

## Verified building blocks (all host-only, zero CUDA)

From `engine/basalt/cmake/`:
- `platform.cmake:71` — `add_library(model_file STATIC src/core/model_file.cpp)`,
  PUBLIC include = `include`, links `platform` + `warnings`. "host-only like platform".
- `programs.cmake:101` — `add_library(tokenizer STATIC src/program/tokenizer/bpe.cpp
  unicode_flags.cpp pretok_qwen35.cpp pretok_glm4.cpp)` (+ `pretok_joyai.cpp` for
  deepseek41). PUBLIC include = `include` only.
- `include/basalt/core/model_file.hpp` — stdlib-only (`cstdint map memory string vector`):
  `FileRange{path,offset,bytes}`, `read_range()`, `read_range_at()`, `Json` parser.
- `include/basalt/program/tokenizer.hpp` — stdlib-only. `Tokenizer::load(vocab_json,
  merges_txt, types_json, err)`, `set_pretokenize(fn)`, `set_ignore_merges`,
  `set_sentencepiece`, `encode(text, parse_special, plain, cuts, out, err)`,
  `token_bytes(id)`, `is_special(id)`. Ids match `tools/tokenizer.py`.

Pack tables live at named ranges: `tokenizer/vocab.json`, `tokenizer/merges.txt`,
`tokenizer/token_type.json` (see `serve/protocol.cpp:279`, `cli/startup.cpp:74`).

`ENC`/`ENCM`/`ENCV` are the **vision** encoder (image → embedding patches), not a text
tokenizer — no shortcut there.

## Steps

1. **`basalt_pipe.{h,cpp}`** — copy `strata_pipe.{h,cpp}` (371/91) verbatim, rename.
   Protocol-agnostic: spawn, `write_line`, `read_line(out[, timeout_ms])`,
   `read_line_with_progress`, `drain_stderr`, `alive`, `kill`, `wait`, `try_reap`.

2. **`basalt_config.{h,cpp}`** — replace `StrataConfig`. Fields: `exe_path`, `args`,
   `model_pack`, `model_name`, `arch`, `cwd`, `pretok` (qwen35|glm4|joyai), `log_level`.
   Keep the JSON loader shape from `strata_config.cpp`; drop the `component:` resolver.

3. **Tokenizer wiring** — add Basalt's `platform`, `model_file`, `tokenizer` as static
   libs in Hali's CMake. Open the pack via `model_file`, `read_range()` the three
   tables, `Tokenizer::load()`, pick `PreTokenize` from `arch`. Cache `token_bytes()`
   for decode.

4. **`basalt_engine.{h,cpp}`** — `Engine` impl. Reuse strata's `build_gen_line()`
   key=val emission and `read_until_done()` loop. Changes:
   - `READY` has no args/cap flags → parse metadata from `INFO k=v` only.
   - Implement `DONE <n> <prompt> <pms> <dms> <finish> <accepted> <offered>` stats
     (strata's `parse_done_line` is a stub).
   - Typed `ERR`: `context_overflow`, `context_no_room`, `context_kv_room`.
   - `STOP` (plain, `protocol.cpp:440`) for abort; `BSTOP <slot>` only for batch.
   - `VRAM`/`STATS` → real `memory_info()`/`memory_kv_percent()` (strata returns 0.0).
   - Optional: `CACHE CLEAR`, `SLEEP`/`WAKE`, `grammar=`, `logit_bias=`.

5. **Stop-sequence matcher** — Basalt has no stop key (`serve/util/text.py:90
   stop_strings()` is Python-side, max 4). Replace strata's per-token suffix compare
   with an incremental matcher over a byte buffer: keep a tail of
   `max_stop_len-1` bytes, match on flush, emit the prefix before the match.

6. **Chat template layer** — the bulk of the work. Basalt keeps it in Python:
   `serve/models/` = 10 dialect modules + `modelfile.py`, 213 `def`s. Decide:
   (a) small Jinja-subset renderer in C++, or (b) hand-written per-model dialects.
   Must cover: role markers, BOS/EOS, tool-call formatting, reasoning/thinking tags
   (`think_temp`/`think_close` exist as engine keys), and template-derived stops.

7. **Factory + build + tests** — `create_basalt_engine(const BasaltConfig&)` in
   `engine_factory.{h,cpp}`; `target_sources(hali PRIVATE src/engine/basalt/*.cpp)`
   (CMakeLists.txt:200 pattern); unit tests for pipe, config, tokenizer, stop matcher.

8. **Vendoring** — `engine/basalt` is untracked; make it a submodule like
   `engine/llama.cpp` so steps 1-3 have a stable source tree.

## Open decision
Step 6(a) vs 6(b). (a) is less code but Jinja-subset semantics are fiddly;
(b) is more code but mirrors the tested Python dialects and is easier to get right
per model. Recommend starting with (b) for one model (qwen) to prove the pipeline,
then extract shared pieces.

---

## Progress log

### 2026-12-09 — Steps 1, 2 done (pipe + config), build green

**Landed:**
- `src/engine/basalt/basalt_pipe.h` / `.cpp` — `BasaltPipe`, protocol-agnostic
  child-process wrapper. Same API surface as `StrataPipe` (`spawn`, `write_line`,
  `read_line(out[, timeout_ms])`, `read_line_with_progress`, `drain_stderr`,
  `alive`, `kill`, `wait`, `try_reap`, `exit_code`, `has_exited`, `error`, `pid`).
- `src/engine/basalt/basalt_config.h` / `.cpp` — `BasaltConfig` with
  `exe_path`, `args`, `arg_list`, `model_pack`, `model_name`, `arch`, `cwd`,
  `pretok`, `log_level`, `config_path`; `argv()`, `validate()`,
  `basalt_config_load()`, `basalt_config_from_env()`, `basalt_split_args()`,
  `basalt_expand_home()`. No `component:` resolver (dropped per plan).
- Build wiring: main `CMakeLists.txt` include dir + `target_sources`;
  `tests/CMakeLists.txt` glob, include dir, two new test TUs.
- Tests: `tests/src/basalt_pipe_test.cpp` (12 cases), `tests/src/basalt_config_test.cpp`
  (9 cases), registered in `tests/src/main.cpp`.
- **Result: 968/968 tests pass.**

**Deviations from the plan (deliberate):**
1. The `strata` branch lives in a pruned worktree (`.hali/wt-strata`); `git worktree`
   is not a permitted subcommand and `git show` truncates `strata_pipe.cpp` (~371 lines).
   So `basalt_pipe` was written fresh against the documented API rather than copied
   verbatim. Behaviour is a superset: same framing, same timeout semantics.
2. `spawn()` now takes `std::vector<std::string>` argv; `spawn_cmd()` splits a command
   string with quote awareness. Strata's naive space-split broke any path containing a
   space — that bug is fixed and covered by `test_quoted_paths_survive_split`.
3. `basalt_split_args()` lives in `basalt_config` and is shared by the pipe, so the
   splitter is defined once.

**Blocked / not started:**
- Step 3 (tokenizer wiring) needs `engine/basalt` vendored — the directory does not
  exist in the working tree. Remote is already in `.git/config`:
  `https://github.com/jesdga95/basalt.git`. Step 8 (submodule) must come first.
- Steps 4-6 (engine impl, stop matcher, chat templates) depend on step 3.

**Next:** vendor basalt as a submodule, then step 3.

### 2026-12-19 — Design update: no submodule, cmake validation

**Changes:**
1. **No git submodule** - Assume basalt is cloned separately to `engine/basalt`
2. **cmake/basalt.cmake** created - Validates basalt tree exists, errors with helpful
   message if missing, pulls in platform + model_file + tokenizer libs
3. **BASALT.md** created - Setup instructions for users (clone, build, configure)
4. **Tests remain self-standing** - Don't require basalt cloned (test hali's integration code)
5. **Build-time option** - `-DHALI_BASALT=ON` to enable basalt engine

**Implementation:**
- `cmake/basalt.cmake` validates required files, includes basalt's platform.cmake,
  creates `basalt_tokenizer` lib, creates `basalt_libs` imported target
- Main CMakeLists.txt needs: `option(HALI_BASALT "Enable Basalt engine" OFF)` and
  conditional include of cmake/basalt.cmake + target_link_libraries

**Next:** Update main CMakeLists.txt to add HALI_BASALT option and conditional wiring.

### 2026-12-20 — Steps 4, 7 done (engine + factory + wiring), build green

**Landed:**
- `src/engine/basalt/basalt_engine.h` / `.cpp` — `BasaltEngine` class implementing
  the `Engine` interface. Drives `basalt serve` over line-based pipe protocol.
  Implements: `load_model`, `reset`, `add_stop`, `set_max_tokens`, `set_temperature`,
  `set_top_k`, `set_top_p`, `set_min_p`, `set_penalty_*`, `set_seed`, `set_log_level`,
  `add_message`, `next`, `memory_info`, `memory_kv_percent`, `is_memory_flush`,
  capability checks (all return false for RAG/embedding).
- `src/engine/engine_factory.h` / `.cpp` — Added `create_basalt_engine(const BasaltConfig&)`.
- `src/core/config.h` — Added `basalt_enabled_`, `basalt_config_path_`, `basalt_config()` method.
- `src/core/config.cpp` — Implemented `basalt_config()` returning `BasaltConfig`.
- `src/core/agent.h` / `.cpp` — Added `setup_basalt_model()` declaration and implementation.
  Wired into `setup_model()` to check `basalt_enabled_`.
- `CMakeLists.txt` — Always compile basalt sources (they don't depend on external libs).
  Conditional link `basalt_libs` only when `HALI_BASALT=ON`.
- `tests/CMakeLists.txt` — Explicitly added `basalt_engine.cpp` to test sources.

**Result: 968/968 tests pass. Main project builds successfully.**

**Not started:**
- Step 3 (tokenizer wiring) — requires basalt cloned to `engine/basalt`
- Step 5 (stop-sequence matcher) — incremental byte-buffer matcher
- Step 6 (chat template layer) — Jinja-subset renderer or per-model dialects

**Next:** Clone basalt to `engine/basalt`, then implement step 3 (tokenizer wiring).

### 2026-12-20 — Step 3 partial: tokenizer wrapper (pimpl pattern)

**Landed:**
- `src/engine/basalt/basalt_tokenizer.h` — `BasaltTokenizer` class with pimpl pattern
  to avoid exposing basalt headers. API: `load()`, `load_tables()`, `encode()`,
  `decode()`, `vocab_size()`, `is_special()`, `token_bytes()`.
- `src/engine/basalt/basalt_tokenizer.cpp` — Implementation with `#if HALI_HAVE_BASALT`
  guard. Real implementation uses basalt's `Tokenizer` and `model_file` when available;
  stub implementation returns errors when `HALI_BASALT=OFF`.
- `CMakeLists.txt` — Added `basalt_tokenizer.cpp` to target sources.

**Result: 968/968 tests pass. Main project builds successfully.**

**Not started:**
- Step 5: Stop-sequence matcher (incremental byte-buffer)
- Step 6: Chat template layer (Jinja-subset or per-model dialects)

**Next:** Implement stop-sequence matcher and chat template layer.