# Prime-Agent → Hali Adaptation

> Source: `plans/prime-agent-adaptation.md`

Grounded in hali's current architecture (`src/core/config.cpp`, `src/core/agent.cpp`) and
prime-agent's Rust crate layout (`crates/pa-core/src/`).

---

## 1. Prompt Section Functions (replaces Prompt Layering)

**Decision:** File-based prompt layering is **not** required. The system prompt
is built once at session start and lives in the KV cache until reset — there
is no per-turn overhead. The real benefit needed is developer ergonomics:
editing one section without scrolling through a 200-line string literal.

**Approach:** Split `build_system_prompt()` into per-section functions, each
returning a string literal. No file I/O, no path resolution, no CMake install
rules.

**Already done:**
- `prompt_identity()` ✓
- `prompt_audio()` ✓
- `prompt_knowledge()` ✓

**Remaining:**
- Extract `prompt_core()` — reasoning protocol, execution model, tool protocol
- Extract `prompt_file_ops()` — file writing rules, code style, patching rules
- Extract `prompt_interaction()` — interaction guidelines, auto-restart protocol

Target shape:
```cpp
std::string HaliConfig::build_system_prompt() const {
  std::string p;
  p += prompt_identity();
  p += prompt_core();
  p += prompt_file_ops();
  p += prompt_interaction();
  p += prompt_audio();
  p += prompt_knowledge();
  return p;
}
```

**Effort:** ~15 min. **Risk:** None. Pure refactor, no behaviour change.

---

## 2. Skill System (launch-time)

**Current state (hali):** No skill concept. All "behaviours" are hardcoded in
the system prompt.

**Design:** Skills are markdown files loaded at launch via `--skill <filename>`.
The developer chooses which skill(s) to load — the agent does not discover
or load skills at runtime. No `TOOL:SKILL`, no scanning, no runtime dispatch.

### Plan

1. **Create `skills/` directory** in the project root (sibling to `src/`):
   ```
   skills/
     compact.md
     goal.md
     refine.md
   ```

2. **Add `--skill` CLI flag** (repeatable):
   ```
   hali --skill skills/compact.md --skill skills/goal.md
   ```
   - Each flag appends the file path to a `std::vector<std::string> skill_files_`
     in `HaliConfig`.

3. **In `build_system_prompt()`:** after the core sections, append each
   skill file's contents:
   ```cpp
   for (const auto &path : skill_files_) {
     p += "\n" + read_file(path);
   }
   ```
   - If a file is missing, print a warning to stderr and skip it.

4. **SKILL.md format** (keep it simple, markdown):
   ```markdown
   # Skill: Compact
   ## When to use
   ...
   ## Instructions
   ...
   ```

5. **Tests:** `tests/src/tools/skills_generated_test.cpp` — verify `--skill` with a valid
   file appends to the prompt, missing file produces a warning and is
   skipped, multiple `--skill` flags compose in order.

**Effort:** ~1 hr. **Risk:** Very low. Additive, no existing code changes.

---

## 3. Refinement / Planner ✓

**Current state (hali):** No task decomposition. The agent works through
requests ad-hoc.

**Target (from prime-agent):** `refinement/planner.rs` takes a user goal and
produces a structured plan (list of steps with status). The agent works
through steps sequentially, marking them complete.

**Done:**
- `src/tools/planner.h` / `src/tools/planner.cpp` — PlanStep + Planner class ✓
- `Agent::planner_` member in `agent.h` ✓
- `TOOL:PLAN` in `agent.cpp` dispatch (set/add/advance/skip/display) ✓
- `restart()` appends active plan to SESSION.md ✓
- `skills/planning.md` — opt-in skill for planning workflow ✓
- `tests/src/tools/test_planner.cpp` — all passing ✓
- CMakeLists.txt includes `planner.cpp` ✓

### Plan

1. **Create `src/tools/planner.h` / `src/tools/planner.cpp`:**
   ```cpp
   struct PlanStep {
     std::string description;
     enum Status { Pending, Active, Done, Skipped };
     Status status;
   };

   class Planner {
   public:
     void set_goal(const std::string &goal);
     std::vector<PlanStep> steps() const;
     void advance();           // mark current Done, next Active
     void skip(size_t idx);
     std::string to_markdown() const;  // for display / SESSION.md
     bool complete() const;
   private:
     std::string goal_;
     std::vector<PlanStep> steps_;
     size_t current_ = 0;
   };
   ```

2. **Plan generation:** Two options (pick one):
   - **(a) LLM-generated:** Send a short prompt to the model:
     `"Break this task into 3-7 concrete steps: <goal>"`. Parse the
     numbered list into `PlanStep` vectors.
   - **(b) Heuristic:** For now, a single-step plan (the goal itself).
     Upgrade to (a) later. Start with (b) to get the plumbing in place.

3. **Integrate into `agent.cpp`:**
   - At session start (or when user gives a multi-step task), create a
     `Planner` instance.
   - After each tool result, call `planner.advance()` if the step is done.
   - Include `planner.to_markdown()` in the system prompt or as a
     persistent reminder message.

4. **`TOOL:PLAN`** — new tool that displays the current plan:
   ```
   TOOL:PLAN
   HALI_END_TOOL
   → HALI_TOOL_RESULT: [plan markdown]
   ```

5. **SESSION.md integration:** When auto-restart triggers, include
   `planner.to_markdown()` in the session snapshot.

6. **Tests:** `tests/src/tools/test_planner.cpp` — step creation, advance, skip,
   complete, markdown output.

**Effort:** ~4 hrs (heuristic) / ~8 hrs (LLM-generated). **Risk:** Medium —
parsing LLM output for plan steps is fragile; start heuristic.

---

## 4. Compact Skill

**Current state (hali):** No conversation compaction. KV cache grows until
the auto-restart threshold, then the session is lost.

### Plan

1. **Create `skills/compact.md`:**
   ```markdown
   # Skill: Compact
   ## When to use
   When KV cache is above 70% and the task is not yet complete.
   ## Instructions
   1. Summarise the conversation so far in ≤ 10 lines:
      - What was asked
      - What was done (files read/modified, key decisions)
      - What remains
   2. Write the summary to `COMPACT.md` in the sandbox.
   3. Call TOOL:RESTART.
   On restart, read `COMPACT.md` to restore context.
   ```

2. **No code changes needed** — developer launches with
   `hali --skill skills/compact.md`. The agent follows the instructions
   using existing tools (WRITE, RESTART).

3. **Optional enhancement:** Add a `compact_threshold` setting (default 70%)
   to `HaliConfig`. When KV crosses it, the system prompt appends:
   `"⚠ KV at X% — consider compacting"`.

**Effort:** ~30 min. **Risk:** Very low.

---

## 5. Goal Skill

**Current state (hali):** No explicit goal tracking.

### Plan

1. **Create `skills/goal.md`:**
   ```markdown
   # Skill: Goal
   ## When to use
   At the start of a non-trivial task.
   ## Instructions
   1. State the goal in one sentence.
   2. Define 2-5 success criteria (checkable conditions).
   3. Write the goal + criteria to `GOAL.md` in the sandbox.
   4. After each major step, re-read `GOAL.md` and check off criteria.
   5. When all criteria are met, declare the goal complete.
   ```

2. **No code changes** — developer launches with `hali --skill skills/goal.md`.

3. **Synergy with Planner (item 3):** The Planner's steps map to the goal's
   success criteria. `GOAL.md` is the "what", `Planner` is the "how".

**Effort:** ~15 min. **Risk:** Very low.

---

## 6. ~~Skill Creator~~ (dropped)

With launch-time skills, creating a new skill is just writing a `.md` file
in `skills/`. The developer does this directly — no agent-guided meta-skill
needed. If desired, a `skills/TEMPLATE.md` can serve as a starting point:

```markdown
# Skill: <Name>
## When to use
...
## Instructions
1. ...
```

**Effort:** 0. **Risk:** N/A.

---

## 7. AGENTS.md / Knowledge File Integration

**Current state (hali):** `prompt_knowledge()` already loads knowledge files
and appends them to the system prompt. `AGENTS.md` in the project root is
already picked up if listed in `knowledge_files_`.

**Target (from prime-agent):** `AGENTS.md` is the canonical project
knowledge file, always loaded.

### Plan

1. **Auto-detect `AGENTS.md`:** In `HaliConfig` constructor (or
   `load_settings()`), if `AGENTS.md` exists in the sandbox root and is not
   already in `knowledge_files_`, add it automatically.

2. **Priority ordering:** Load `AGENTS.md` first, then any other knowledge
   files. This matches prime-agent's convention.

3. **No new tools needed** — existing `prompt_knowledge()` handles it.

4. **Tests:** `tests/src/core/knowledge_test.cpp` — create a temp `AGENTS.md`,
   verify it appears in `build_system_prompt()`.

**Effort:** ~30 min. **Risk:** Very low.

---

## Summary & Suggested Order

| # | Item | Effort | Depends On |
|---|------|--------|------------|
| 1 | Prompt Section Functions | 15 min | — |
| 2 | Skill System (--skill flag) | 1 hr | — |
| 3 | Refinement/Planner | 4-8 hrs | — |
| 4 | Compact Skill | 30 min | 2 |
| 5 | Goal Skill | 15 min | 2 |
| 6 | Skill Creator | dropped | — |
| 7 | AGENTS.md Auto-detect | 30 min | — |

**Suggested implementation order:**
1. **Prompt section functions** (quick, already partially done)
2. **AGENTS.md auto-detect** (quick win)
3. **Skill System** (`--skill` flag + `skills/` dir)
4. **Compact + Goal** (just write the .md files)
5. **Planner** (most complex, standalone)

Total estimated effort: **~7-11 hrs** for full implementation.