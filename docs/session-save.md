# Session Save (`/session`)

> Source: `plans/09-session-save.md`

## Goal

Add a `/session` slash command that saves the current conversation as a
structured `SESSION.md` document using the existing `format_session_md()`
function, complementing the existing `/save` (flat text dump).

## Context

- **`/save`** (`main.cpp:147`) → `Tui::save_chat(file)` → filters out
  system/logo lines, writes remaining lines as plain text. Useful for
  sharing a transcript, but loses structure.
- **`format_session_md()`** (`src/tools/file.cpp:415`) → parses raw chat lines and
  produces a structured document with:
  - Timestamp
  - Current Task (last user message)
  - Pending Actions (tool invocations)
  - Errors
  - Last Output
- `format_session_md` is already used internally by `Agent::reset_conversation`
  for KV-failsafe recovery (`src/core/agent.cpp:616,649`), but is not exposed as a
  user-facing command.

## Design

### New command: `/session [file]`

- **No argument** → saves to `SESSION.md` in the sandbox root.
- **With argument** → saves to the given path (same semantics as `/save`).
- Output is the result of `format_session_md(tui.get_chat())`.
- If the target file already exists, show a confirmation dialog
  (reuse `Tui::confirm_dialog`) before overwriting.

### Changes

#### 1. `src/ui/tui.h` — add method declaration

```cpp
std::string save_session(const std::string &file) const;
```

#### 2. `src/ui/tui.cpp` — implement `Tui::save_session`

```cpp
std::string Tui::save_session(const std::string &file) const {
  auto lines = get_chat();
  if (lines.empty()) {
    return "Nothing to save";
  }
  std::string content = format_session_md(lines);
  std::ofstream ofs(file);
  if (!ofs) {
    return std::format("Failed to save session to {}", file);
  }
  ofs << content;
  ofs.close();
  return std::format("Session saved to {}", file);
}
```

- `get_chat()` already exists and returns the filtered line vector.
- `format_session_md` is declared in `file.h` — add `#include "file.h"`
  to `tui.cpp` if not already present.

#### 3. `src/main.cpp` — wire up `/session` in `handle_slash`

Insert after the existing `/save` block:

```cpp
if (verb == "/session") {
  std::string path = rest.empty()
    ? cfg.sandbox_ + "/SESSION.md"
    : rest;
  // Confirm overwrite if file exists
  std::error_code ec;
  if (fs::exists(path, ec) && !ec) {
    if (!tui.confirm_dialog("Overwrite " + path + "?")) {
      tui.append_line(ICON_SYS + "Cancelled.");
      tui.redraw_all();
      return;
    }
  }
  tui.append_line(ICON_TOOL + tui.save_session(path));
  tui.redraw_all();
  return;
}
```

#### 4. `src/ui/ui_text.cpp` — add `/session` to `/help` output

Add a line to the help text:

```
/session [file]  Save structured session snapshot (SESSION.md format)
```

### Files touched

| File | Change |
|---|---|
| `src/ui/tui.h` | Declare `save_session` |
| `src/ui/tui.cpp` | Implement `save_session`, add `#include "file.h"` |
| `src/main.cpp` | Add `/session` handler in `handle_slash` |
| `src/ui/ui_text.cpp` | Add `/session` to help text |

### What is NOT changed

- `format_session_md()` — used as-is, no modifications needed.
- `Tui::save_chat()` / `/save` — unchanged, still available for flat dumps.
- `Agent` — no changes; this is a TUI-level command.

## Edge cases

- **Empty conversation** → `get_chat()` returns empty vector →
  `save_session` returns "Nothing to save".
- **File exists** → confirmation dialog before overwrite.
- **Path outside sandbox** → `save_session` writes directly (same as
  `save_chat`); no sandbox validation needed since this is a user-initiated
  save, not a tool write.
- **No argument** → defaults to `SESSION.md` in sandbox root.

## Testing

- Run a conversation with tool calls, then `/session` → verify the
  output file contains timestamp, task, pending actions, last output.
- `/session` with no conversation → "Nothing to save".
- `/session existing.md` → confirmation dialog appears.
- `/save` still works as before (flat text).