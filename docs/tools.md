# Tools

## TOOL:BUILD

**Status:** Implemented

Pre-approved build tool that detects the project's build system and runs
compile/test/clean without shell interpretation.

- **Detection:** `CMakeLists.txt` → CMake/Make, `pom.xml` → Maven
- **Modes:** `build`, `test`, `clean`, `all` (default)
- **Safety:** Commands constructed in C++ from fixed templates + sandbox path.
  No shell metacharacters possible. Output truncated at 4096 chars.
- **Files:** `src/tools/build.h`, `src/tools/build.cpp`

## TOOL:SEARCH

**Status:** Implemented

Sandbox-checked search tool replacing `grep`, `wc`, `find`, `ls` from the
RUN allowlist.

- **Flags:** `--recursive`, `--line-numbers`, `--count`, `--line-count`,
  `--files-only`, `--include=<glob>`, `--context=<n>`, `--name`
- **Safety:** All paths pass `path_in_sandbox()` before access
- **Output:** Truncated at 4096 chars

## MCP Client

**Status:** Implemented

Hali can connect to external MCP servers to consume their tools.

- **Files:** `src/tools/mcp_client.h/cpp`, `src/tools/mcp_format.h/cpp`
- **Config:** `mcp_host`, `mcp_port` in `hali.config.json`

## MCP Server

**Status:** Planned

Expose hali's tools as an MCP server (JSON-RPC 2.0) so external agents
(Claude Desktop, Cursor) can drive hali's sandbox capabilities.

- **Tools exposed:** read, write, patch, search, list, run, build
- **Security:** Bind to `127.0.0.1` only. No auth in v1.
- **Config:** `mcp_server_port` (default 0 = disabled)
- **Files:** `src/tools/mcp_server.h/cpp` (new)

## Structured Output Parsing

**Status:** Planned

Multi-strategy fallback for parsing LLM output into structured data:
1. Strict JSON
2. Fenced JSON (````json ... ````)
3. Lenient JSON (strip non-JSON preamble)
4. Regex key-value
5. Raw passthrough

**Files:** `src/tools/structured_output.h/cpp` (new)

## /session Command

**Status:** Planned

Saves the current conversation as a structured `SESSION.md` using
`format_session_md()`. Complements `/save` (flat text dump).

- **No argument** → saves to `SESSION.md` in sandbox root
- **With argument** → saves to given path
- **Overwrite** → confirmation dialog