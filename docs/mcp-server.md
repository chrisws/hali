# MCP Server

> Source: `plans/04-mcp-server.md`

## Goal

Expose hali's tools (file read/write/patch, build, search, run) as an MCP
server so external agents can drive hali's sandbox capabilities.

## Context

- Hali currently has an MCP **client** (`src/tools/mcp_client.h/cpp`) for
  *consuming* external MCP tools.
- Strata's `serve/mcp.py` is a full MCP **server** in Python: JSON-RPC 2.0
  framing, tool schema registration, session-scoped state, error propagation.
- If hali becomes an MCP server, other agents (Claude Desktop, Cursor, etc.)
  could use hali's file/build/search tools directly.

## Changes

### 1. New file: `src/tools/mcp_server.h` / `src/tools/mcp_server.cpp`
- `class McpServer`
  - `void start(int port);` — bind TCP, accept JSON-RPC connections.
  - `void stop();`
  - Tool registration:
    ```cpp
    struct McpTool {
      std::string name;
      std::string description;
      std::string input_schema_json;  // JSON Schema
      std::function<std::string(const std::string&)> handler;
    };
    void register_tool(McpTool tool);
    ```
  - JSON-RPC dispatch: `initialize`, `tools/list`, `tools/call`.
  - Error responses follow MCP spec: `{"jsonrpc":"2.0","error":{...}}`.

### 2. Tool registrations (in `src/main.cpp` or a new `src/mcp_tools.cpp`)
- Map existing hali tools to MCP tool schemas:
  - `read_file` → `TOOL:READ`
  - `write_file` → `TOOL:WRITE`
  - `patch_file` → `TOOL:PATCH`
  - `search` → `TOOL:SEARCH`
  - `list_files` → `TOOL:LIST`
  - `run_command` → `TOOL:RUN`
  - `build` → `TOOL:BUILD`
- Each handler wraps the existing C++ function, serialises result to JSON.

### 3. `src/core/config.h/cpp` — add `mcp_server_port` (default 0 = disabled)
- Only start the server if port > 0.

### 4. Security
- Bind to `127.0.0.1` only by default.
- No auth in v1 (local-only). Document that remote exposure needs a reverse
  proxy with auth.

## Tests
- `tests/src/tools/mcp_server_test.cpp`
  - Start server on ephemeral port.
  - Send `initialize` → verify response.
  - Send `tools/list` → verify tool names.
  - Send `tools/call` with `read_file` → verify content.
  - Send malformed JSON-RPC → verify error response.

## Effort
~4-6 hours. The JSON-RPC framing is straightforward; the main work is
mapping hali's tool interfaces to MCP schemas.

## References
- `forks/Strata/serve/mcp.py` — server architecture, tool registration
- `src/tools/mcp_client.h/cpp` — existing MCP protocol knowledge
- MCP spec: https://modelcontextprotocol.io