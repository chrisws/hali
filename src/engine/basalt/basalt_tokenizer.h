// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// basalt_tokenizer.h - Wrapper for Basalt's CPU-only BPE tokenizer
//
// Loads tokenizer tables from a .basalt model pack and provides
// encode/decode functions for text tokenization.
#ifndef BASALT_TOKENIZER_H
#define BASALT_TOKENIZER_H

#include <string>
#include <vector>
#include <cstdint>
#include <memory>

namespace hali {

// Pretokenizer types supported by Basalt
enum class PretokType {
  QWEN35,   // Qwen 3.5 style
  GLM4,     // GLM-4 style
  CASED,    // Cased (default)
  JOYAI     // JoyAI (DeepSeek 4.1)
};

//
// BasaltTokenizer wraps Basalt's tokenizer for use in Hali.
// Loads tables from a .basalt model pack and provides encode/decode.
// Uses pimpl to avoid exposing basalt headers.
//
class BasaltTokenizer {
public:
  BasaltTokenizer();
  ~BasaltTokenizer();

  // Load tokenizer from a .basalt model pack.
  bool load(const std::string &pack_path, PretokType pretok = PretokType::CASED);

  // Load tokenizer from raw table data (for testing).
  bool load_tables(const std::string &vocab_json,
                   const std::string &merges_txt,
                   const std::string &types_json,
                   PretokType pretok = PretokType::CASED);

  // Check if tokenizer is loaded.
  bool loaded() const;

  // Encode text to token IDs.
  bool encode(const std::string &text, std::vector<int32_t> &out, bool parse_special = false);

  // Decode token IDs to text.
  std::string decode(const std::vector<int32_t> &ids) const;

  // Get vocabulary size.
  size_t vocab_size() const;

  // Check if a token ID is special.
  bool is_special(int32_t id) const;

  // Get the raw bytes for a token ID.
  std::string token_bytes(int32_t id) const;

  // Get the last error message.
  const std::string &error() const { return error_; }

  // Set pretokenizer type (must be called before load).
  void set_pretok(PretokType pretok) { pretok_ = pretok; }

  // Get current pretokenizer type.
  PretokType pretok() const { return pretok_; }

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  std::string error_;
  PretokType pretok_ = PretokType::CASED;
};

}  // namespace hali

#endif  // BASALT_TOKENIZER_H