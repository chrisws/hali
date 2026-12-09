// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// strata_bpe.h - lightweight GPT-2 BPE tokenizer for Strata engine
//
// Loads a HuggingFace-style BPE tokenizer from vocab.json + merges.txt.
// Used by StrataEngine to encode prompts and decode generated tokens.
#ifndef STRATA_BPE_H
#define STRATA_BPE_H
#include <string>
#include <vector>
#include <unordered_map>
#include <utility>
#include <functional>
// Hash for pair<string,string> keys (BPE merge ranks)
struct PairHash {
  size_t operator()(const std::pair<std::string, std::string> &p) const noexcept {
    size_t h1 = std::hash<std::string>{}(p.first);
    size_t h2 = std::hash<std::string>{}(p.second);
    return h1 ^ (h2 + 0x9e3779b9 + (h1 << 6) + (h1 >> 2));
  }
};
// ---------------------------------------------------------------------------
// StrataBpe - GPT-2 BPE tokenizer
// ---------------------------------------------------------------------------
struct StrataBpe {
  StrataBpe() = default;
  ~StrataBpe() = default;
  // non-copyable
  StrataBpe(const StrataBpe &) = delete;
  StrataBpe &operator=(const StrataBpe &) = delete;
  // Load from a tokenizer directory containing vocab.json and merges.txt.
  // Returns true on success; `err` receives a message on failure.
  bool load(const std::string &tokenizer_dir, std::string &err);
  // Encode text into a sequence of token IDs.
  std::vector<int32_t> encode(const std::string &text) const;
  // Decode a sequence of token IDs into text.
  std::string decode(const int32_t *tokens, size_t n) const;
  // Decode a single token ID.
  std::string decode_token(int32_t id) const;
  // Number of tokens in the vocabulary.
  int32_t n_vocab() const { return static_cast<int32_t>(_id_to_token.size()); }
  // EOS token ID (0 if not set)
  int32_t eos_token() const { return _eos_token; }
private:
  // Pre-tokenize: split text into initial sub-word pieces
  std::vector<std::string> pretokenize(const std::string &text) const;
  // Apply BPE merges to a single pre-tokenized piece
  std::string bpe_encode_piece(const std::string &piece) const;
  // token → id
  std::unordered_map<std::string, int32_t> _token_to_id;
  // id → token
  std::vector<std::string> _id_to_token;
  // merge rank: (first, second) → priority (lower = applied first)
  std::unordered_map<std::pair<std::string, std::string>, int32_t, PairHash> _merge_rank;
  // EOS token ID
  int32_t _eos_token = 0;
};
#endif // STRATA_BPE_H