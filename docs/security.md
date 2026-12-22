# Security Audit

**Date:** 2026-07-11
**Scope:** File and command tools in `src/core/agent.cpp`, `src/tools/file.cpp`, `src/core/agent_utils.cpp`, `src/core/config.cpp`, `src/tools/mcp_client.cpp`

## Summary

The sandbox boundary is partially enforced in code (WRITE, PATCH, APPEND,
MKDIR) and partially enforced only by the system prompt (READ, LIST, EXISTS,
RUN, CURL, MCP).

## Findings

### CRITICAL

| # | Issue | Detail |
|---|-------|--------|
| 1 | `TOOL:READ` — no sandbox check | `resolve_path` passes absolute paths through. `TOOL:READ /etc/shadow` works. |
| 2 | `TOOL:LIST` — no sandbox check | `TOOL:LIST /` enumerates root filesystem. |
| 3 | `TOOL:EXISTS` — no sandbox check | `TOOL:EXISTS /root/.ssh/id_rsa` probes for keys. |
| 4 | `TOOL:RUN` allowlist includes file readers | `cat`, `head`, `tail`, `grep`, `find`, `ls` run without confirmation. |
| 5 | `hasDangerousPatterns` misses chaining | No check for `&&`, `;`, backtick, `$()`, `cp`, `mv`, `dd`, `chmod`. |

### HIGH

| # | Issue | Detail |
|---|-------|--------|
| 6 | `TOOL:APPEND` path mismatch | Sandbox check uses resolved `path`, but `tool_append` receives raw `arg1`. |
| 7 | `join_path` absolute override | `if (b[0] == '/') return b;` — latent escape vector. |
| 8 | `TOOL:CURL` no URL restrictions | SSRF to `169.254.169.254`, data exfiltration via query params. |
| 9 | User-approved RUN persisted permanently | Once `python` approved, allowed forever. Prompt injection risk. |

### MEDIUM

| # | Issue | Detail |
|---|-------|--------|
| 10 | `TOOL:MCP` no argument validation | External tool surface, prompt-level only. |
| 11 | `file.cpp` no internal path validation | Trusts caller; check lives only in `agent.cpp`. |

## Fix Plan

| Priority | Fix | Effort |
|----------|-----|--------|
| P0 | Add `path_in_sandbox` to READ, LIST, EXISTS | ~6 lines |
| P0 | Fix APPEND: pass `path` not `arg1` | 1 line |
| P1 | Extend `hasDangerousPatterns` (chaining, cp, mv, dd, chmod) | ~10 lines |
| P1 | Remove file-readers from RUN allowlist; use TOOL:SEARCH | ~5 lines |
| P1 | Add URL restrictions to CURL (block private/link-local) | ~20 lines |
| P2 | Internal path validation in `file.cpp` | ~15 lines |
| P2 | Fix `join_path` absolute override | ~3 lines |
| P2 | Print approved RUN commands at startup; add TTL | ~25 lines |
| P3 | MCP argument validation | TBD |

## Unit Test Specs

Test files: `tests/src/tools/security_scan_test.cpp`,
`tests/src/core/run_allowed_test.cpp`,
`tests/src/tools/curl_test.cpp`,
`tests/src/tools/file_test.cpp`

Key test categories:
- Sandbox escape (absolute paths, `../` traversal)
- RUN allowlist (removed commands prompt, allowed commands pass)
- Dangerous pattern detection (all chaining operators)
- CURL URL blocking (loopback, link-local, private ranges)
- APPEND path resolution
- RUN approval transparency (startup print, TTL expiry, revoke)