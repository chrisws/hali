# Audio

## Phase 1: Celebration & Feedback Tones

**Status:** Implemented (rewritten with real-time callback)

Uses [miniaudio](https://github.com/mackron/miniaudio) (single-header, MIT).
No system packages required.

### Events

| Event | Sound | Duration |
|-------|-------|----------|
| `TaskComplete` | Ascending major arpeggio (C5-E5-G5-C6) | ~1.2s |
| `TaskError` | Low A2 buzz | ~0.4s |
| `ToolDone` | 880 Hz tick | ~0.15s |
| `SessionEnd` | Descending tone | ~0.8s |
| `UserPrompt` | Subtle ding | ~0.3s |

### Architecture (post-rewrite)

Real-time synthesis via miniaudio `dataCallback`:
- Samples generated on-the-fly in audio callback thread (no pre-rendering)
- Global phase persists across notes (seamless transitions)
- Linear ramps (up to 512 samples) replace exponential decay
- 48kHz sample rate
- Non-blocking `play()` — enqueues `Sound` objects, callback pulls from queue
- Thread-safe queue (`std::deque<Sound*>` + `std::mutex`), capped at 250

### Config

```json
{
  "audio": {
    "enabled": false,
    "volume": 0.5,
    "tool_tick": false,
    "user_prompt": false
  }
}
```

### Files

- `miniaudio/miniaudio.h` (vendored)
- `src/ui/audio_impl.cpp` (MINIAUDIO_IMPLEMENTATION)
- `src/ui/audio.h` / `src/ui/audio.cpp`
- `tests/audio_test.cpp`

## Phase 2: Spoken Voice (TTS)

**Status:** Planned

Shell out to external TTS binary (`espeak-ng` or `piper`). No linked
dependency. Hali just uses `fork()`/`exec()` with an argv array.

- `tts::speak(text)` — synchronous
- `tts::speak_async(text)` — detached subprocess
- Config: `tts_engine`, `tts_voice`, `tts_enabled`
- Never passes arbitrary user input to shell

## Phase 3: Custom WAV Jingles

**Status:** Planned (stretch)

Users drop `.wav` files into `~/.config/hali/sounds/`.
`audio::play_file(path)` via `ma_sound_decode` + `ma_device_play`.

## Design Principles

- No audio device → silent no-op (headless, Docker, CI)
- One sound at a time (no mixing)
- Default volume 0.5; tick/prompt sounds off by default
- No TTS models bundled — user installs the engine