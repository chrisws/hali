# Conversation State

## State Invariants

**Status:** Planned

Explicit invariant checks to catch subtle state drift (lost tool results,
mismatched file reads, token budget overruns).

### `ConversationState` struct

```cpp
struct ConversationState {
  int        turn_number;
  int        expected_tool_results;
  int        received_tool_results;
  int        files_read, files_written, files_patched;
  std::set<std::string> read_files, written_files;
  int        kv_usage_pct;
  int        restart_count;
  void validate() const;  // throws/logs on violation
};
```

### Invariants checked at end of each turn

- `expected_tool_results == received_tool_results`
- No file written without being read first
- KV > 95% with `restart_count == 0` → should have restarted

On violation: log warning + inject "state anomaly" note into next prompt.

## Failsafe Auto-Continue

**Status:** Planned

After an unexpected KV flush (not the normal restart protocol), the agent
automatically resumes from scraped session context:

- **`run_turn()`:** On flush → `reset_conversation()` + inject "continue"
  prompt → fall through to generation loop
- **`invoke_tool()`:** On flush → `reset_conversation()` + re-inject the
  tool result → continue turn loop
- **Guard:** `flush_count_` counter, max 3 retries per turn. Reset at
  start of each new user turn.

The normal restart protocol (KV 92% → SESSION.md → `TOOL:RESTART`) is
unchanged.

## Session Management

### `/session` Command

Saves structured `SESSION.md` via `format_session_md()`. Complements
`/save` (flat text). See [tools.md](tools.md).

### Continuous SESSION.md

**Status:** Planned

Update SESSION.md after every turn so the OMG handler always has a fresh
recovery point. Tracks: current task, files modified, pending actions,
last output (truncated to 500 chars).

### Pruning Integration

See [performance.md](performance.md) for the multi-level context pruning
design. The OMG handler (Level 4) uses SESSION.md as the recovery point.