# Suffix Drafting

> Source: `plans/08-suffix-drafting.md`

## Goal

Add a lightweight suffix (n-gram) drafter as a secondary draft source
alongside MTP, improving t/s when MTP acceptance is low.

## Context

- Strata's `src/spec/controller.cpp` supports TWO draft sources: MTP and
  suffix lookup. The controller picks the better source each step based on
  expected tokens/ms.
- Strata's `src/spec/suffix_drafter.cpp` matches the last N tokens against
  earlier context and drafts the continuation.
- Hali only uses MTP. When MTP acceptance drops (e.g., creative text,
  code with novel patterns), there's no fallback drafter.
- Suffix drafting is cheap (hash table lookup) and helps with repetitive
  or structured text (boilerplate, repeated patterns, code templates).

## Changes

### 1. New file: `src/engine/llama/llama_sb_suffix.h` / `src/engine/llama/llama_sb_suffix.cpp`
```cpp
class SuffixDrafter {
public:
  void init(int max_ngram = 4, int max_entries = 65536);
  void add_context(const llama_token* tokens, int n);
  // Returns up to `max_draft` tokens that follow the last `ngram_len` tokens
  // in the context. Empty vector = no match.
  std::vector<llama_token> draft(const llama_token* recent, int ngram_len,
                                  int max_draft) const;
  void clear();
private:
  // Hash map: ngram key → continuation tokens
  std::unordered_map<uint64_t, std::vector<llama_token>> table_;
  int max_ngram_;
};
```

- **Key:** hash the last `ngram_len` tokens into a `uint64_t` (FNV-1a or
  similar).
- **Value:** the next 1-4 tokens that followed that n-gram in context.
- **`add_context()`:** called during prefill and after each accepted token,
  sliding a window over the token sequence.
- **`draft()`:** look up the last `ngram_len` tokens, return the stored
  continuation if found.

### 2. `src/engine/llama/llama_sb.h` — add to `Llama` class
```cpp
SuffixDrafter suffix_;
bool suffix_enabled_ = false;
int  suffix_ngram_ = 4;       // n-gram length
int  suffix_max_draft_ = 2;   // max tokens to draft
```

### 3. `src/engine/llama/llama_sb_mtp.cpp` — integrate into `mtp_round()`
- After MTP drafting, if `k == 0` (no MTP drafts) OR MTP acceptance was
  low in the recent window, try the suffix drafter:
  ```cpp
  if (k == 0 && suffix_enabled_) {
    auto s_draft = suffix_.draft(recent_tokens, suffix_ngram_, suffix_max_draft_);
    if (!s_draft.empty()) {
      // use s_draft as the draft tokens for this round
      // (same verify/accept path as MTP drafts)
    }
  }
  ```
- The verify/accept/rollback path is shared — only the draft source differs.

### 4. `src/core/config.h` — add config fields
```cpp
bool suffix_enabled_ = false;
int  suffix_ngram_ = 4;
int  suffix_max_draft_ = 2;
```

### 5. `src/core/agent.cpp` — pass through in `setup_model()`
```cpp
load.suffix_enabled = cfg_.suffix_enabled_;
load.suffix_ngram = cfg_.suffix_ngram_;
load.suffix_max_draft = cfg_.suffix_max_draft_;
```

## Design notes

- Suffix drafting is a **fallback**, not a replacement. MTP is the primary
  drafter. Suffix only kicks in when MTP produces no drafts or very low
  acceptance.
- The n-gram table is bounded (65536 entries) to limit memory.
- ngram_len of 4 is a good default: short enough to find matches, long
  enough to be specific.
- This is intentionally simple — not a full n-gram language model. Just
  "I've seen these 4 tokens before, here's what followed."

## Tests
- `tests/suffix_drafter_test.cpp`
  - Add context, verify draft returns expected continuation.
  - No match → empty vector.
  - Table overflow → oldest entries evicted.
  - Clear → empty table.
- Integration: enable suffix + MTP, verify t/s improvement on repetitive text.

## Effort
~3-4 hours. The drafter is simple; the integration into `mtp_round()` is
the main work.

## References
- `forks/Strata/src/spec/suffix_drafter.cpp` — suffix drafting pattern
- `forks/Strata/src/spec/controller.cpp` — source selection logic
- `src/engine/llama/llama_sb_mtp.cpp` — integration point (`mtp_round()`)
- `src/engine/llama/llama_sb.h` — Llama class