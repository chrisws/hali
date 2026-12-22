# Plan: Hali Strata Adaptor — Direct Binary Integration

## Status: Investigating

## Goal
Get Hali's `src/engine/strata/` adaptor working with the pre-compiled Strata
engine binary at:
```
~/.local/share/strata/components/shapes/q4_lite/engine/0.1.77-linux-x86_64-cuda-cuda13/strata-q4-lite
```

## Findings

### 1. Binary Location & Component System

- The binary is a **pre-compiled component**, not built from source.
- Path pattern: `~/.local/share/strata/components/shapes/<shape>/engine/<version>-<platform>/<program>`
- For our case: `shapes/q4_lite/engine/0.1.77-linux-x86_64-cuda-cuda13/strata-q4-lite`
- The `component:` reference system in `strata_control/engine_component.py`:
  - `components_dir()` → `~/.local/share/strata/components` (Linux, via XDG_DATA_HOME)
  - `expand("component:strata-q4-lite/strata-q4-lite")` resolves to the full path
  - `split_reference()` parses `component:<name>/<program>`
  - A component can hold multiple programs (e.g. `strata` for GGUF, `strata-q4-lite` for .strata builds)

### 2. Run Config (Source of Truth)

File: `engine/Strata/terminal/strata-qwen4-35b-a3b-compact.json`

| Field | Value | Notes |
|---|---|---|
| `exe` | `component:strata-q4-lite/strata-q4-lite` | Resolved via component system |
| `args` | `--model <.strata> --ple-gguf <.gguf> --max-ctx 131072 --kv int8` | Full spawn args |
| `tokenizer` | `~/github/Strata-data/packs/qwen4-35b-a3b-compact/tokenizer` | Directory, not a codec class |
| `arch` | `qwen4exp_q4_lite` | Architecture identifier |
| `model_name` | `qwen4-35b-a3b-compact` | Display name |
| `port` | `8080` | Network protocol option |
| `cwd` | `engine/Strata/terminal` | Working directory |
| `drafting` | `off` | Drafting disabled |
| `effort` | `high` | Inference effort level |
| `thinking` | `on` | Thinking mode enabled |
| `qwen4_mtp` | path to MTP .strata file | Multi-token prediction model |
| `qwen4_mtp_mode` | `auto` | MTP mode |
| `gpu` | `0` | GPU device index |

Model files:
- Main model: `~/github/Strata-data/models/qwen4-35b-a3b/Qwen4-35B-A3B-Compact.strata`
- PLE GGUF: `~/github/Strata-data/models/qwen4-35b-a3b/Qwen4-35B-A3B-PLE-Q8_0.gguf`
- MTP: `~/github/Strata-data/models/qwen4-35b-a3b/Qwen4-35B-A3B-MTP.strata`

### 3. Existing Hali Adaptor Issues

File: `src/engine/strata/strata_engine.{h,cpp}`

| Issue | Current | Needed |
|---|---|---|
| Binary name | `strata-hy4` (compile-time `STRATA_BINARY_PATH`) | `strata-q4-lite` at known component path |
| Spawn args | `--model <path>` only | `--model <.strata> --ple-gguf <.gguf> --max-ctx <n> --kv <type>` |
| Tokenizer | `PackBpeCodec` (wrong — for draft models) | Tokenizer from config path |
| INFO parse | Expects JSON (`INFO {"name":...}`) | Actually key=value format |
| Protocol | GEN/PP/T/DONE/STOP/QUIT | Needs verification against actual binary |

### 4. Pipe Layer

File: `src/engine/strata/strata_pipe.{h,cpp}`

- Looks solid and transport-agnostic
- Spawns child, reads/writes lines over stdin/stdout
- Has timeout support, kill, reap
- **Likely fine as-is** for pipe-based communication

### 5. Python Serve Layer (Reference)

- `serve/server.py` has `StrataEngine` class (line ~833)
- Spawns C++ binary via `subprocess.Popen`
- Protocol: INFO → READY → GEN → PP → T → DONE
- Also supports network mode (port 8080)

"## 6. Spawn Command
The binary is spawned with `--serve` as the first flag:
```
strata-q4-lite

- [ ] What is the exact line protocol the binary speaks? (verify by running it)
- [ ] How does tokenization work? Is the tokenizer a directory with specific files?
- [ ] Does the binary support `--serve` flag for pipe mode, or is it always network?
- [ ] What does the INFO line actually look like (key=value format)?
- [ ] Can Hali read the run config JSON directly, or should paths be configured elsewhere?
- [ ] Is the `port` field always present, or only for network mode?
- [ ] What are the `--ple-gguf` and MTP args for — are they optional?

## Next Steps

1. Investigate `serve/server.py` StrataEngine class for exact protocol
2. Investigate the tokenizer directory structure
3. Determine if `--serve` flag exists or if pipe mode is default
4. Sketch revised adaptor design
5. Patch `src/engine/strata/` co

## 11. Revised Adaptor Design (Sketch)

### Key Changes from Current Code

1. **Binary discovery**: Read the run config JSON (e.g. `strata-qwen4-35b-a3b-compact.json`)
   or accept the binary path + model args as configuration. Resolve `component:`
   references to actual paths under `~/.local/share/strata/components/`.

2. **Spawn command**: `strata-q4-lite --serve --model <.strata> --ple-gguf <.gguf> --max-ctx <n> --kv <type>`
   (not just `--model <path>`)

3. **INFO parsing**: Change from JSON to key=value:
   ```cpp
   // Old: INFO {"name":"...","n_vocab":...}
   // New: INFO name=... n_vocab=... n_ctx=...
   // Parse: split on whitespace, then partition each token on '='
   ```

4. **READY parsing**: Extract ctx, stop, hold, holdb capabilities:
   ```cpp
   // READY 131072 stop hold
   // f[1] = ctx, f[2:] = capability flags
   ```

5. **GEN line**: Match the q4s sampling_keys format exactly:
   ```
   GEN <max> [temperature=F] [top_p=F] [top_k=N] [min_p=F] [penalty_*=F] [penalty_last_n=N] [seed=N] <ids>
   ```
   - Only include non-default values
   - top_k capped at 64
   - penalty_last_n defaults to 64 if any penalty present

6. **Tokenizer**: Replace PackBpeCodec with the correct tokenizer.
   The tokenizer is a directory at the config path. Need to determine its format
   (likely a HuggingFace-style tokenizer with tokenizer.json or similar).
   Options:
   a. Use a C++ tokenizer library (e.g. HF tokenizers C++ binding)
   b. Spawn a tokenizer subprocess
   c. Pre-tokenize and pass token IDs

7. **Pipe layer**: Keep as-is (strata_pipe.h/cpp is solid)

8. **Error handling**: Add ERR line handling in read_until_done

### Files to Modify
- `src/engine/strata/strata_engine.h` — update ModelInfo, Sampling, remove PackBpeCodec
- `src/engine/strata/strata_engine.cpp` — fix load_model, parse_info_line, build_gen_line, read_until_done
- `src/engine/strata/strata_pipe.h/cpp` — likely no changes
- New: tokenizer module (TBD based on format investigation)
- New: config loader (read run config JSON)

### Configuration Approach
The adaptor needs:
- Binary path (or component reference to resolve)
- Model args (--model, --ple-gguf, --max-ctx, --kv)
- Tokenizer path
- Working directory (optional)

These could come from:
a. A Hali config file (JSON)
b. Command-line arguments to Hali
c. Environment variables
d. Hardcoded defaults 

"## 12. Tokenizer (Resolved — llama.cpp approach)"

Directory: `~/github/Strata-data/packs/qwen4-35b-a3b-compact/tokenizer/`

Files:
- `tokenizer.json` — HF tokenizer definition
- `vocab.json` — vocabulary
- `merges.txt` — BPE merges
- `token_type.json` — token types
- `chat_template.jinja` — chat template

Details from `tokenizer.json`:
- **Type**: GPT-2 BPE with Qwen3.5 pre-tokenization
- **Vocab size**: 248,077
- **Merges**: 247,587
- **EOS token ID**: 248,046
- **BOS**: none (`add_bos_token: false`)
- **Pre-tokenizer**: custom Qwen3.5 pattern (handles contractions, CJK, numbers, punctuation)

"**C++ integration**: Use llama.cpp's `llama_vocab` + `llama_tokenizer`.
Since the Strata adaptor is part of the regular build (not a separate
CMake option), llama.cpp is always linked. We write a small loader
(`strata_vocab_loader`) that reads `vocab.json` + `merges.txt` into a
`llama_vocab`, then uses `llama_tokenizer` for encode/decode.
No new external dependencies. Replaces the incorrect `PackBpeCodec`."

## 13. Architecture Decision (Final)

- **No CMake option** — Strata adaptor is part of the regular build.
  It's isolated (process supervisor + pipe protocol + tokenizer), no Strata
  libraries to link against.
- **Runtime selection**: `hali --strata /path/to/strata-config.json`
  enables the Strata backend. Without the flag, Hali uses its default.
- **Config**: the run config JSON is the single source of truth.
  Hali reads `exe`, `args`, `tokenizer`, `model_name`, `arch` from it.
"- **Tokenizer**: llama.cpp `llama_vocab` + `llama_tokenizer` (already linked)."
- **Component resolution**: Hali resolves `component:<name>/<prog>` to
  `~/.local/share/strata/components/shapes/<shape>/engine/<ver>-<platform>/<prog>`.