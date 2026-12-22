# Plan: Multi-Track Music Project

## Overview
Extend the existing single-track `TOOL:PLAY` into a multi-track project system with
stereo mixing, per-track volume/pan, drum notation, and JSON persistence.
Gated behind `audio.enable_multi_track` in config.

## 1. Config Changes

Add to the `audio` section in `config.h` / `config.cpp`:

```
bool audio_multi_track_ = false;   // audio.enable_multi_track
```

- Read from `audio.enable_multi_track` in JSON
- Write back on save
- When `false`: `TOOL:MUSIC` is not registered, no prompt section injected
- When `true`: `TOOL:MUSIC` registered, prompt section added via `prompt_audio()`

## 2. Data Model

### Project JSON (`.hali/projects/<name>.json`)

```json
{
  "name": "my_song",
  "tempo": 120,
  "tracks": [
    {
      "name": "bass",
      "script": "C2:0.5 E2:0.5 G2:0.5 C3:0.5",
      "volume": 80,
      "pan": 0
    },
    {
      "name": "drums",
      "script": "K S K H K S K S",
      "volume": 70,
      "pan": 0
    },
    {
      "name": "melody",
      "script": "C4 E4 G4 C5",
      "volume": 90,
      "pan": 25
    }
  ]
}
```

Field notes:
- `tempo`: global BPM (int, default 120)
- `tracks[]`: ordered array
  - `name`: display name (string)
  - `script`: raw note script string (parsed on playback)
  - `volume`: 0-100 (int, default 80)
  - `pan`: -100 (full left) to +100 (full right), 0 = centre (int, default 0)

### C++ structs (new file: `src/ui/music_project.h`)

```cpp
struct MusicTrack {
  std::string name;
  std::string script;
  int volume = 80;    // 0-100
  int pan = 0;        // -100..+100
};

struct MusicProject {
  std::string name;
  int tempo = 120;
  std::vector<MusicTrack> tracks;

  // persistence
  bool save(const std::string &dir) const;
  static MusicProject load(const std::string &path);
  static std::vector<std::string> list(const std::string &dir);
};
```

## 3. Stereo Backend Changes

Current: `audio::init(44100, 1)` — mono.

Changes to `src/ui/audio.h` / `audio.cpp`:

1. **Init stereo**: change default channels to 2.
2. **New mix API**:
   ```cpp
   struct TrackMix {
     std::vector<NoteEvent> events;
     float volume = 0.8f;   // 0.0..1.0
     float pan = 0.0f;      // -1.0 (L) .. +1.0 (R)
   };

   /**
    * Mix and play multiple tracks simultaneously in stereo.
    * Each track's notes are rendered to sine samples,
    * then mixed with per-track volume and pan (equal-power panning).
    * Tracks of different lengths: shorter tracks tail off,
    * longer tracks continue to their natural end.
    */
   void play_mix(const std::vector<TrackMix> &tracks, int sample_rate = 44100);
   ```
3. **Equal-power pan**:
   ```
   gain_L = cos(pan * π/4)   // pan in -1..+1
   gain_R = sin(pan * π/4)
   ```
4. **Existing mono APIs** (`play_tone`, `play_melody`, `play_chord`, `play_events`)
   continue to work — they route to centre (pan=0) in the stereo buffer.
5. **`save_wav`** updated to support stereo output (2 channels).

## 4. Drum Notation

Extend the script parser (`play_script`) with new token types:

| Token | Sound          | Freq/Type         |
|-------|----------------|-------------------|
| `K`   | Kick drum      | 60 Hz sine, fast decay |
| `S`   | Snare          | 200 Hz + noise burst |
| `H`   | Closed hi-hat  | 8000 Hz, very short |
| `O`   | Open hi-hat    | 7000 Hz, longer decay |
| `T`   | Tom            | 150 Hz sine, medium decay |

- These use the same duration system: `K:0.5` = kick with 0.5s duration
- They coexist with pitch notes in the same script string
- The parser returns them as `NoteEvent` entries with the mapped frequency
- (Noise-based sounds like snare/hihat can be approximated with short
  high-freq sine bursts for now — true noise synthesis is a future enhancement)

## 5. Tool Interface

Single tool: `TOOL:MUSIC <command> [args...]`

| Command | Args | Description |
|---------|------|-------------|
| `create` | `<name>` | Create new empty project, save to `.hali/projects/<name>.json` |
| `load` | `<name>` | Load project from disk into active session |
| `list` | — | List all projects in `.hali/projects/` |
| `add` | `<track_name> <script>` | Add a new track with the given note script |
| `set` | `<track_num> <volume\|pan\|script> <value>` | Modify a track property (1-indexed) |
| `remove` | `<track_num>` | Remove a track by number |
| `tempo` | `<bpm>` | Set global tempo |
| `play` | — | Mix and play all tracks simultaneously |
| `show` | — | Display project layout (text table) |
| `save` | — | Save current project to disk |
| `clear` | — | Remove all tracks from current project |

### Prompt section (injected when `audio_multi_track_` is true)

```
## TOOL:MUSIC — Multi-Track Project
  TOOL:MUSIC <command> [args]

Commands:
  create <name>                    Create a new project
  load <name>                      Load a saved project
  list                             List all projects
  add <track_name> <script>        Add a track (script = note tokens)
  set <n> <volume|pan|script> <v>  Modify track n (1-indexed)
  remove <n>                       Remove track n
  tempo <bpm>                      Set global tempo
  play                             Play all tracks mixed
  show                             Display project layout
  save                             Save to disk
  clear                          Clear all tracks

Notes:
- Pitch notes: C4 D#5 E-3 (letter + accidental + octave)
- Drum tokens: K(kick) S(snare) H(hi-hat) O(open hat) T(tom)
- Duration: append :0.5 for explicit seconds
- Chords: [C4 E4 G4]
- Pan: -100 (left) to +100 (right), 0 = centre
- Volume: 0-100
- Example: TOOL:MUSIC add bass "C2:0.5 E2:0.5 G2:0.5 C3:0.5"
- Example: TOOL:MUSIC add drums "K S K H K S K S"
- Example: TOOL:MUSIC set 2 pan -25
- Example: TOOL:MUSIC play
```

## 6. Show Display

`TOOL:MUSIC show` renders a text table:

```
Project: my_song  |  Tempo: 120 BPM  |  Tracks: 3
┌──────┬─────────────────────┬────────┬────────┬───────┐
│ #    │ Name                │ Volume │ Pan    │ Notes │
├──────┼─────────────────────┼────────┼────────┼───────┤
│ 1    │ bass                │ 80     │  C     │  12   │
│ 2    │ drums               │ 70     │  C     │   8   │
│ 3    │ melody              │ 90     │  R 25% │  16   │
└──────┴─────────────────────┴────────┴────────┴───────┘
```

- Volume shown as number + bar: `████████░░ 80`
- Pan shown as `L 50%`, `C`, `R 25%`
- Notes = count of note tokens in the script

## 7. Playback Mixing Logic

1. Parse each track's script into `NoteEvent` vectors
2. Convert each event to raw sine samples (stereo, with pan applied)
3. Determine total duration = max of all track durations
4. Allocate a stereo buffer of `total_duration * sample_rate` samples per channel
5. For each track, add its samples into the buffer at offset 0
   (all tracks start together; shorter tracks simply have zeros after they end)
6. Apply per-track volume gain before summing
7. Clamp to [-1.0, 1.0] to prevent clipping
8. Play the mixed buffer through the audio device

## 8. Implementation Steps

### Phase 1: Stereo Backend
- [ ] Change `audio::init()` default to stereo (2 channels)
- [ ] Add `TrackMix` struct and `play_mix()` to `audio.h`/`audio.cpp`
- [ ] Implement equal-power panning in the mix
- [ ] Update `save_wav` for stereo
- [ ] Verify existing mono APIs still work (centre-panned)

### Phase 2: Drum Tokens
- [ ] Extend `play_script()` parser to recognise K/S/H/O/T tokens
- [ ] Map to appropriate frequencies
- [ ] Add unit tests for drum token parsing

### Phase 3: Project Data Model
- [ ] Create `src/ui/music_project.h` with `MusicTrack` and `MusicProject`
- [ ] Implement JSON save/load/list using existing JSON library
- [ ] Create `.hali/projects/` directory on first use
- [ ] Add unit tests for save/load round-trip

### Phase 4: Tool Registration
- [ ] Add `audio_multi_track_` to config (read/write/prompt)
- [ ] Register `TOOL:MUSIC` in `agent_dispatch.cpp` (gated on config)
- [ ] Implement all subcommands
- [ ] Add prompt section to `prompt_audio()`

### Phase 5: Show Display
- [ ] Implement `show` command with formatted table output
- [ ] Use `TOOL:TABLE`-style formatting or direct text rendering

### Phase 6: Tests
- [ ] Unit tests: project save/load/list
- [ ] Unit tests: drum token parsing
- [ ] Unit tests: stereo mix (verify pan gains)
- [ ] Unit tests: track add/set/remove
- [ ] Integration: create → add tracks → save → load → verify

## 9. Files Touched

| File | Change |
|------|--------|
| `src/ui/audio.h` | Add `TrackMix`, `play_mix()`, stereo init |
| `src/ui/audio.cpp` | Stereo mixing, pan, drum freq mapping |
| `src/ui/music_project.h` | **New** — `MusicTrack`, `MusicProject` |
| `src/ui/music_project.cpp` | **New** — JSON save/load/list |
| `src/core/config.h` | Add `audio_multi_track_` |
| `src/core/config.cpp` | Read/write/prompt for multi_track |
| `src/core/agent_dispatch.cpp` | Register `TOOL:MUSIC` |
| `tests/src/music_project_test.cpp` | **New** — unit tests |
| `.hali/projects/` | **New** — project storage directory |

## 10. Out of Scope (Future)
- True noise synthesis for drums (white noise, filtered)
- Per-track tempo
- Loop regions
- MIDI import/export
- Waveform visualization
- Multiple simultaneous projects
- Effects (reverb, delay, distortion)

</|think|>
- User confirmed all suggestions
- Need to write a formal plan file
- Cover: data model, stereo backend, drum tokens, tool interface, config, implementation steps
- Save to .hali/plans/
</|think|>

Let me write the formal plan.

TOOL:WRITE .hali/plans/plan-multi-track.md # Plan: Multi-Track Music Project

## Overview
Extend the existing single-track `TOOL:PLAY` into a multi-track project system with
stereo mixing, per-track volume/pan, drum notation, and JSON persistence.
Gated behind `audio.enable_multi_track` in config.

## 1. Config Changes

Add to the `audio` section in `config.h` / `config.cpp`:

```
bool audio_multi_track_ = false;   // audio.enable_multi_track
```

- Read from `audio.enable_multi_track` in JSON
- Write back on save
- When `false`: `TOOL:MUSIC` is not registered, no prompt section injected
- When `true`: `TOOL:MUSIC` registered, prompt section added via `prompt_audio()`

## 2. Data Model

### Project JSON (`.hali/projects/<name>.json`)

```json
{
  "name": "my_song",
  "tempo": 120,
  "tracks": [
    {
      "name": "bass",
      "script": "C2:0.5 E2:0.5 G2:0.5 C3:0.5",
      "volume": 80,
      "pan": 0
    },
    {
      "name": "drums",
      "script": "K S K H K S K S",
      "volume": 70,
      "pan": 0
    },
    {
      "name": "melody",
      "script": "C4 E4 G4 C5",
      "volume": 90,
      "pan": 25
    }
  ]
}
```

Field notes:
- `tempo`: global BPM (int, default 120)
- `tracks[]`: ordered array
  - `name`: display name (string)
  - `script`: raw note script string (parsed on playback)
  - `volume`: 0-100 (int, default 80)
  - `pan`: -100 (full left) to +100 (full right), 0 = centre (int, default 0)

### C++ structs (new file: `src/ui/music_project.h`)

```cpp
struct MusicTrack {
  std::string name;
  std::string script;
  int volume = 80;    // 0-100
  int pan = 0;        // -100..+100
};

struct MusicProject {
  std::string name;
  int tempo = 120;
  std::vector<MusicTrack> tracks;

  // persistence
  bool save(const std::string &dir) const;
  static MusicProject load(const std::string &path);
  static std::vector<std::string> list(const std::string &dir);
};
```

## 3. Stereo Backend Changes

Current: `audio::init(44100, 1)` — mono.

Changes to `src/ui/audio.h` / `audio.cpp`:

1. **Init stereo**: change default channels to 2.
2. **New mix API**:
   ```cpp
   struct TrackMix {
     std::vector<NoteEvent> events;
     float volume = 0.8f;   // 0.0..1.0
     float pan = 0.0f;      // -1.0 (L) .. +1.0 (R)
   };

   /**
    * Mix and play multiple tracks simultaneously in stereo.
    * Each track's notes are rendered to sine samples,
    * then mixed with per-track volume and pan (equal-power panning).
    * Tracks of different lengths: shorter tracks tail off,
    * longer tracks continue to their natural end.
    */
   void play_mix(const std::vector<TrackMix> &tracks, int sample_rate = 44100);
   ```
3. **Equal-power pan**:
   ```
   gain_L = cos(pan * π/4)   // pan in -1..+1
   gain_R = sin(pan * π/4)
   ```
4. **Existing mono APIs** (`play_tone`, `play_melody`, `play_chord`, `play_events`)
   continue to work — they route to centre (pan=0) in the stereo buffer.
5. **`save_wav`** updated to support stereo output (2 channels).

## 4. Drum Notation

Extend the script parser (`play_script`) with new token types:

| Token | Sound          | Freq/Type         |
|-------|----------------|-------------------|
| `K`   | Kick drum      | 60 Hz sine, fast decay |
| `S`   | Snare          | 200 Hz + noise burst |
| `H`   | Closed hi-hat  | 8000 Hz, very short |
| `O`   | Open hi-hat    | 7000 Hz, longer decay |
| `T`   | Tom            | 150 Hz sine, medium decay |

- These use the same duration system: `K:0.5` = kick with 0.5s duration
- They coexist with pitch notes in the same script string
- The parser returns them as `NoteEvent` entries with the mapped frequency
- (Noise-based sounds like snare/hihat can be approximated with short
  high-freq sine bursts for now — true noise synthesis is a future enhancement)

## 5. Tool Interface

Single tool: `TOOL:MUSIC <command> [args...]`

| Command | Args | Description |
|---------|------|-------------|
| `create` | `<name>` | Create new empty project, save to `.hali/projects/<name>.json` |
| `load` | `<name>` | Load project from disk into active session |
| `list` | — | List all projects in `.hali/projects/` |
| `add` | `<track_name> <script>` | Add a new track with the given note script |
| `set` | `<track_num> <volume\|pan\|script> <value>` | Modify a track property (1-indexed) |
| `remove` | `<track_num>` | Remove a track by number |
| `tempo` | `<bpm>` | Set global tempo |
| `play` | — | Mix and play all tracks simultaneously |
| `show` | — | Display project layout (text table) |
| `save` | — | Save current project to disk |
| `clear` | — | Remove all tracks from current project |

### Prompt section (injected when `audio_multi_track_` is true)

```
## TOOL:MUSIC — Multi-Track Project
  TOOL:MUSIC <command> [args]

Commands:
  create <name>                    Create a new project
  load <name>                      Load a saved project
  list                             List all projects
  add <track_name> <script>        Add a track (script = note tokens)
  set <n> <volume|pan|script> <v>  Modify track n (1-indexed)
  remove <n>                       Remove track n
  tempo <bpm>                      Set global tempo
  play                             Play all tracks mixed
  show                             Display project layout
  save                             Save to disk
  clear                          Clear all tracks

Notes:
- Pitch notes: C4 D#5 E-3 (letter + accidental + octave)
- Drum tokens: K(kick) S(snare) H(hi-hat) O(open hat) T(tom)
- Duration: append :0.5 for explicit seconds
- Chords: [C4 E4 G4]
- Pan: -100 (left) to +100 (right), 0 = centre
- Volume: 0-100
- Example: TOOL:MUSIC add bass "C2:0.5 E2:0.5 G2:0.5 C3:0.5"
- Example: TOOL:MUSIC add drums "K S K H K S K S"
- Example: TOOL:MUSIC set 2 pan -25
- Example: TOOL:MUSIC play
```

## 6. Show Display

`TOOL:MUSIC show` renders a text table:

```
Project: my_song  |  Tempo: 120 BPM  |  Tracks: 3
┌──────┬─────────────────────┬────────┬────────┬───────┐
│ #    │ Name                │ Volume │ Pan    │ Notes │
├──────┼─────────────────────┼────────┼────────┼───────┤
│ 1    │ bass                │ 80     │  C     │  12   │
│ 2    │ drums               │ 70     │  C     │   8   │
│ 3    │ melody              │ 90     │  R 25% │  16   │
└──────┴─────────────────────┴────────┴────────┴───────┘
```

- Volume shown as number + bar: `████████░░ 80`
- Pan shown as `L 50%`, `C`, `R 25%`
- Notes = count of note tokens in the script

## 7. Playback Mixing Logic

1. Parse each track's script into `NoteEvent` vectors
2. Convert each event to raw sine samples (stereo, with pan applied)
3. Determine total duration = max of all track durations
4. Allocate a stereo buffer of `total_duration * sample_rate` samples per channel
5. For each track, add its samples into the buffer at offset 0
   (all tracks start together; shorter tracks simply have zeros after they end)
6. Apply per-track volume gain before summing
7. Clamp to [-1.0, 1.0] to prevent clipping
8. Play the mixed buffer through the audio device

## 8. Implementation Steps

### Phase 1: Stereo Backend
- [ ] Change `audio::init()` default to stereo (2 channels)
- [ ] Add `TrackMix` struct and `play_mix()` to `audio.h`/`audio.cpp`
- [ ] Implement equal-power panning in the mix
- [ ] Update `save_wav` for stereo
- [ ] Verify existing mono APIs still work (centre-panned)

### Phase 2: Drum Tokens
- [ ] Extend `play_script()` parser to recognise K/S/H/O/T tokens
- [ ] Map to appropriate frequencies
- [ ] Add unit tests for drum token parsing

### Phase 3: Project Data Model
- [ ] Create `src/ui/music_project.h` with `MusicTrack` and `MusicProject`
- [ ] Implement JSON save/load/list using existing JSON library
- [ ] Create `.hali/projects/` directory on first use
- [ ] Add unit tests for save/load round-trip

### Phase 4: Tool Registration
- [ ] Add `audio_multi_track_` to config (read/write/prompt)
- [ ] Register `TOOL:MUSIC` in `agent_dispatch.cpp` (gated on config)
- [ ] Implement all subcommands
- [ ] Add prompt section to `prompt_audio()`

### Phase 5: Show Display
- [ ] Implement `show` command with formatted table output
- [ ] Use `TOOL:TABLE`-style formatting or direct text rendering

### Phase 6: Tests
- [ ] Unit tests: project save/load/list
- [ ] Unit tests: drum token parsing
- [ ] Unit tests: stereo mix (verify pan gains)
- [ ] Unit tests: track add/set/remove
- [ ] Integration: create → add tracks → save → load → verify

## 9. Files Touched

| File | Change |
|------|--------|
| `src/ui/audio.h` | Add `TrackMix`, `play_mix()`, stereo init |
| `src/ui/audio.cpp` | Stereo mixing, pan, drum freq mapping |
| `src/ui/music_project.h` | **New** — `MusicTrack`, `MusicProject` |
| `src/ui/music_project.cpp` | **New** — JSON save/load/list |
| `src/core/config.h` | Add `audio_multi_track_` |
| `src/core/config.cpp` | Read/write/prompt for multi_track |
| `src/core/agent_dispatch.cpp` | Register `TOOL:MUSIC` |
| `tests/src/music_project_test.cpp` | **New** — unit tests |
| `.hali/projects/` | **New** — project storage directory |

## 10. Out of Scope (Future)
- True noise synthesis for drums (white noise, filtered)
- Per-track tempo
- Loop regions
- MIDI import/export
- Waveform visualization
- Multiple simultaneous projects
- Effects (reverb, delay, distortion)