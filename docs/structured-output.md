# Structured Output Parsing

> Source: `plans/01-structured-output-parsing.md`

## Goal

Adopt Strata's multi-strategy fallback pattern for parsing LLM output into
structured data, improving robustness of tool-call and MCP response handling.

## Context

- Strata's `serve/structured.py` uses a cascade: strict JSON → lenient JSON →
  regex extraction → raw passthrough.
- Hali's `src/tools/mcp_format.h/cpp` currently handles MCP response formatting but
  lacks a general-purpose "extract structured data from LLM text" utility.
- `src/util/json.h/cpp` provides a JSON parser but no recovery from malformed input.

## Changes

### 1. New file: `src/tools/structured_output.h` / `src/tools/structured_output.cpp`
- `struct StructuredResult { std::string json; std::string raw; int strategy; };`
- `StructuredResult extract_structured(const std::string& llm_output);`
- Strategy cascade:
  1. **Strict JSON** — try `json::parse()` on the full string.
  2. **Fenced JSON** — extract content between ```json ... ``` fences, then parse.
  3. **Lenient JSON** — strip leading/trailing non-JSON text (find first `{`
     or `[`, last `}` or `]`), then parse.
  4. **Regex key-value** — for simple `key: value` patterns, build a JSON object.
  5. **Raw passthrough** — return the original string with `strategy = 4`.

### 2. Integrate into `src/tools/mcp_format.cpp`
- When parsing MCP tool responses, call `extract_structured()` instead of
  direct `json::parse()`.
- Log which strategy succeeded (use existing `logging.h`).

### 3. Integrate into `src/core/agent.cpp`
- When parsing LLM tool-call blocks, use `extract_structured()` for the
  argument JSON.

## Tests
- Unit test file: `tests/structured_output_test.cpp`
- Cases: valid JSON, fenced JSON, JSON with preamble text, malformed JSON,
  empty string, key-value text, nested JSON.

## Effort
~1-2 hours. No new dependencies.

## References
- `forks/Strata/serve/structured.py` — strategy cascade pattern
- `src/util/json.h` — existing JSON parser
- `src/tools/mcp_format.h` — integration point
- `src/core/agent.cpp` — integration point