# Configuration

**Status:** Planned (cleanup)

## Current State

`hali.config.json` has grown to many flat entries. Separate config files
exist for logging and MCP.

## Proposed Structure

Refactor into sub-sections:

```json
{
  "model": { ... },
  "rag": { ... },
  "mtp": {
    "enabled": true,
    "n_max": 3,
    "n_min": 1,
    "p_min": 0,
    "pos_threshold": 0.35,
    "adaptive": true
  },
  "mcp": {
    "host": "127.0.0.1",
    "port": 64342
  },
  "logging": {
    "level": "info",
    "file": "",
    "filter": ""
  },
  "audio": {
    "enabled": false,
    "volume": 0.5,
    "tool_tick": false,
    "user_prompt": false
  }
}
```

## Key Changes

- **Logging** rolled into main config; enabled by default at low level
- **MCP** rolled into main config
- **Audio** off by default
- **`/set` command** refactored and moved to `src/core/config.cpp`
- CLI arguments still override config file values

## Files Affected

- `src/core/config.h` / `src/core/config.cpp`
- `src/main.cpp`
- `src/util/logging.cpp`
- `src/tools/mcp_client.cpp`