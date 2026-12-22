# Fail-Safe Auto-Continue

> Source: `plans/06-failsafe-auto-continue.md`

## Goal

After an unexpected KV flush (the fail-safe path, not the normal restart
protocol), the agent should automatically resume from the scraped session
context without waiting for the user to type "continue."

## Context

- The **normal** restart protocol (KV 92% → write SESSION.md → TOOL:RESTART)
  works fine and is unchanged.
- The **fail-safe** path triggers when `llama_->is_memory_flush()` returns
  true — the KV cache was wiped externally. The harness scrapes what it can
  into a session note via `format_session_md(tui_.get_chat())`.
- Currently both flush detection points stop the agent and wait for user input.

## Current Behaviour

### `run_turn()` (agent.cpp ~line 390)
```cpp
if (!llama_->add_message(*iter_, "user", effective_message)) {
    if (llama_->is_memory_flush()) {
      tui_.append_line(ICON_ERR + "Warning! - memory has been flushed!");
      reset_conversation(cfg_.build_system_prompt() + "\n" + format_session_md(tui_.get_chat()));
    }
    tui_.redraw_all();
    return false;  // ← agent stops, user must type "continue"
}
```

### `invoke_tool()` (agent.cpp ~line 340)
```cpp
if (llama_->is_memory_flush()) {
    tui_.append_line(ICON_ERR + "Warning! - memory has been flushed!");
    reset_conversation(cfg_.build_system_prompt() + "\n" + format_session_md(tui_.get_chat()));
}
// ← tool result was lost, agent sits idle
```

## Changes

### 1. `run_turn()` — auto-continue after flush
Replace the `return false` with an auto-continue:
```cpp
if (!llama_->add_message(*iter_, "user", effective_message)) {
    if (llama_->is_memory_flush()) {
      tui_.append_line(ICON_ERR + "Warning! - memory has been flushed!");
      reset_conversation(cfg_.build_system_prompt() + "\n" + format_session_md(tui_.get_chat()));
      // auto-continue: inject a continue prompt so the agent resumes
      if (llama_->add_message(*iter_, "user",
          "The session context was restored after a memory flush. "
          "Continue with the pending actions from the session state.")) {
        tui_.append_line(ICON_SYS + "Auto-continuing from session context...");
        tui_.redraw_all();
        // fall through — the turn loop below will generate a response
        goto continue_after_flush;  // or restructure to avoid goto
      }
    } else {
      tui_.append_line(ICON_ERR + "add_message: " + llama_->last_error());
    }
    tui_.redraw_all();
    return false;
}
```

**Implementation note:** avoid `goto`. Restructure so the flush path sets a
flag and the code after the `if` block checks it:
```cpp
bool flushed = false;
if (!llama_->add_message(*iter_, "user", effective_message)) {
    if (llama_->is_memory_flush()) {
      tui_.append_line(ICON_ERR + "Warning! - memory has been flushed!");
      reset_conversation(cfg_.build_system_prompt() + "\n" + format_session_md(tui_.get_chat()));
      flushed = llama_->add_message(*iter_, "user",
          "The session context was restored after a memory flush. "
          "Continue with the pending actions from the session state.");
    } else {
      tui_.append_line(ICON_ERR + "add_message: " + llama_->last_error());
    }
    if (!flushed) {
      tui_.redraw_all();
      return false;
    }
    tui_.append_line(ICON_SYS + "Auto-continuing from session context...");
    tui_.redraw_all();
}
```

### 2. `invoke_tool()` — re-inject tool result after flush
After the flush + reset, re-inject the tool result so the agent has it:
```cpp
if (llama_->is_memory_flush()) {
    tui_.append_line(ICON_ERR + "Warning! - memory has been flushed!");
    reset_conversation(cfg_.build_system_prompt() + "\n" + format_session_md(tui_.get_chat()));
    // re-inject the tool result into the new conversation
    const std::string retry_content = TOOL_RESULT + result + memory_info_status();
    if (!llama_->add_message(*iter_, "tool_result", retry_content)) {
      tui_.append_line(ICON_ERR + "failed to re-inject tool result after flush");
    }
    tui_.append_line(ICON_SYS + "Auto-continuing after memory flush...");
}
```

This way the agent gets the tool result it was processing and can continue
the turn loop naturally.

### 3. Guard against flush loops
Add a counter to prevent infinite flush→continue→flush cycles:
```cpp
// in Agent class (agent.h)
int flush_count_ = 0;
static constexpr int MAX_FLUSH_RETRIES = 3;
```

In both flush handlers:
```cpp
if (++flush_count_ > MAX_FLUSH_RETRIES) {
    tui_.append_line(ICON_ERR + "Multiple memory flushes detected. Stopping auto-continue.");
    return false;  // or break
}
```

Reset `flush_count_ = 0` at the start of each new user turn.

## Files Changed
- `src/core/agent.h` — add `flush_count_` member
- `src/core/agent.cpp` — two flush detection sites + counter reset in `run_turn()`

## Tests
- Hard to unit-test without mocking the LLM backend.
- Manual test: force a KV flush (e.g., load a very large context), verify
  the agent auto-continues without user input.
- Verify the flush counter stops after 3 retries.

## Effort
~1 hour. Small, focused change to two code paths.

## References
- `src/core/agent.cpp` — `run_turn()` and `invoke_tool()` flush handlers
- `src/core/agent.cpp` — `restart()` method (existing auto-continue pattern)
- `src/engine/llama/llama_sb.h` — `is_memory_flush()`