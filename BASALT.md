# Basalt Engine Setup

The Basalt connector engine integrates with an external Basalt inference server via a pipe-based protocol. This document explains how to set up the Basalt engine for use with Hali.

## Prerequisites

1. **Basalt source tree** - Clone the Basalt repository to `engine/basalt`:
   ```bash
   git clone https://github.com/jesdga95/basalt.git engine/basalt
   ```

2. **Build Basalt** - Build the Basalt libraries separately:
   ```bash
   cd engine/basalt
   cmake -B build
   cmake --build build
   cd ../..
   ```

3. **Basalt model pack** - Have a `.basalt` model pack ready (e.g., `Qwen4-35B-A3B-STQ-3.000bpw-16GB.basalt`)

## Enabling the Basalt Engine

### Build-time configuration

Enable the Basalt engine when building Hali:

```bash
cmake -B build -DHALI_BASALT=ON
cmake --build build
```

Or if using a custom Basalt location:

```bash
cmake -B build -DHALI_BASALT=ON -DBASALT_DIR=/path/to/basalt
cmake --build build
```

### Runtime configuration

The Basalt engine is selected at runtime via configuration. Create a Basalt run-config JSON file:

```json
{
  "exe_path": "/path/to/basalt/serve",
  "model_pack": "/path/to/model.basalt",
  "model_name": "Qwen4-35B-A3B",
  "arch": "qwen35",
  "pretok": "qwen35",
  "args": "--max-context 131072 --kv int8",
  "log_level": 1
}
```

Or use environment variables:

```bash
export HALI_BASALT_EXE=/path/to/basalt/serve
export HALI_BASALT_PACK=/path/to/model.basalt
export HALI_BASALT_MODEL=Qwen4-35B-A3B
export HALI_BASALT_ARCH=qwen35
export HALI_BASALT_PRETOK=qwen35
export HALI_BASALT_ARGS="--max-context 131072 --kv int8"
```

## Configuration Fields

| Field | Description | Required |
|-------|-------------|----------|
| `exe_path` | Path to Basalt serve binary | Yes |
| `model_pack` | Path to `.basalt` model pack | No |
| `model_name` | Display name for the model | No |
| `arch` | Architecture identifier (qwen35, glm4, deepseek41) | No |
| `pretok` | Pretokenizer dialect (qwen35, glm4, joyai) | No |
| `args` | Spawn arguments (string or array) | No |
| `cwd` | Working directory | No |
| `log_level` | Basalt log level (0=quiet, 1=normal, 2=debug, 3=verbose) | No |

## Architecture Notes

- **No llama.cpp dependency** - Basalt uses its own CPU-only tokenizer
- **External process** - Basalt runs as a child process, communicating via stdin/stdout
- **Protocol** - Line-based protocol: INFO, READY, GEN, DONE, ERR, STOP
- **Tokenizer** - Uses Basalt's `platform`, `model_file`, and `tokenizer` libraries

## Troubleshooting

### "Basalt tree not found" error

Ensure Basalt is cloned to `engine/basalt` and built:
```bash
ls engine/basalt/CMakeLists.txt  # should exist
ls engine/basalt/build/          # should exist after building
```

### "exe_path is empty" error

Set `HALI_BASALT_EXE` environment variable or specify `exe_path` in the config JSON.

### Timeout waiting for INFO/READY

Large models can take several minutes to load. Increase timeouts in the engine code or ensure the model pack is accessible and not corrupted.

## Development

The Basalt engine implementation lives in `src/engine/basalt/`:
- `basalt_config.h/cpp` - Configuration loader
- `basalt_pipe.h/cpp` - Child process pipe wrapper
- `basalt_engine.h/cpp` - Engine interface implementation (to be added)

Tests are in `tests/src/basalt_*_test.cpp`.