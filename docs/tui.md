# TUI

## Popup Refactor

**Status:** Implemented (all 4 stages complete)

Refactored popup dialogs in `src/ui/tui.cpp`:

1. **Shared helper** — `draw_popup_box()` uses single-line borders (`┌─┐│└┘`)
   with theme-aware colors from `ColorTheme`
2. **`show_modal_popup`** — replaced hardcoded double-line border + RGB with helper
3. **`file_picker`** — same refactor; theme colors for title, path, entries, hints
4. **`confirm_dialog`** — converted from inline input-plane prompt to centered popup

### Design

- `ncplane_box_sized` with single-line characters
- Theme colors: `get_popup_background()`, `get_popup_border()`, `get_popup_color()`
- Three themes: Dark, Light, Navy
- `confirm_dialog` layout: prompt text + `[y]es [n]o` hint, accepts y/n/Enter/Esc

## Markdown Table Post-Processing

**Status:** Planned

Post-process LLM output to format pipe-delimited rows into aligned tables
using `TOOL:TABLE` rendering in the TUI.

## Audio Integration

See [audio.md](audio.md) for the full audio/TTS design.