// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#include "strata_bpe.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <set>
#include <filesystem>
#include "json.h"
#include "util/logging.h"
namespace fs = std::filesystem;
// ---------------------------------------------------------------------------
// load
// ---------------------------------------------------------------------------
bool StrataBpe::load(const std::string &tokenizer_dir, std::string &err) {
  // --- Load vocab.json ---
  fs::path vocab_path = fs::path(tokenizer_dir) / "vocab.json";
  if (!fs::exists(vocab_path)) {
    err = "vocab.json not found in: " + tokenizer_dir;
    return false;
  }
  {
    std::ifstream f(vocab_path);
    if (!f) {
      err = "cannot open: " + vocab_path.string();
      return false;
    }
    std::ostringstream oss;
    oss << f.rdbuf();
    std::string content = oss.str();
    auto doc = json::JsonDoc::parse(content);
    if (!doc.is_valid()) {
      err = "JSON parse error in vocab.json";
      return false;
    }
    auto root = doc.get_root();
    if (!root.is_object()) {
      err = "vocab.json root is not an object";
      return false;
    }
    // Iterate over all key-value pairs
    std::vector<std::pair<std::string, json::JsonValue>> pairs;
    root.get_pairs(pairs);
    for (const auto &[token_str, val] : pairs) {
      int32_t token_id = val.get_int();
      _token_to_id[token_str] = token_id;
      if (static_cast<size_t>(token_id) >= _id_to_token.size()) {
        _id_to_token.resize(token_id + 1);
      }
      _id_to_token[token_id] = token_str;
    }
  }
  if (_token_to_id.empty()) {
    err = "vocab.json is empty";
    return false;
  }
  // --- Load merges.txt ---
  fs::path merges_path = fs::path(tokenizer_dir) / "merges.txt";
  if (!fs::exists(merges_path)) {
    err = "merges.txt not found in: " + tokenizer_dir;
    return false;
  }
  {
    std::ifstream f(merges_path);
    if (!f) {
      err = "cannot open: " + merges_path.string();
      return false;
    }
    std::string line;
    int32_t rank = 0;
    while (std::getline(f, line)) {
      // Skip comments and empty lines
      if (line.empty() || line[0] == '#') {
        continue;
      }
      // Each line: "token1 token2"
      size_t space = line.find(' ');
      if (space == std::string::npos) {
        continue;
      }
      std::string first  = line.substr(0, space);
      std::string second = line.substr(space + 1);
      // Remove trailing whitespace from second
      while (!second.empty() && (second.back() == '\r' || second.back() == '\n' || second.back() == ' ')) {
        second.pop_back();
      }
      _merge_rank[{first, second}] = rank++;
    }
  }
  if (_merge_rank.empty()) {
    err = "merges.txt is empty";
    return false;
  }
  // --- Find EOS token ---
  // Common EOS tokens: <|endoftext|>, <|im_end|>,
  auto try_eos = [&](const char *name) {
    auto it = _token_to_id.find(name);
    if (it != _token_to_id.end()) {
      _eos_token = it->second;
    }
  };
  try_eos("<|endoftext|>");
  try_eos("<|im_end|>");
  try_eos("<|eot_id|>");
  return true;
}
// ---------------------------------------------------------------------------
// pretokenize - GPT-2 style pre-tokenization
// ---------------------------------------------------------------------------
std::vector<std::string> StrataBpe::pretokenize(const std::string &text) const {
  std::vector<std::string> pieces;
  if (text.empty()) {
    return pieces;
  }
  size_t i = 0;
  size_t n = text.size();
  size_t start = 0;
  auto flush = [&](size_t end) {
    if (end > start) {
      pieces.push_back(text.substr(start, end - start));
    }
    start = end;
  };
  while (i < n) {
    unsigned char c = text[i];
    // CJK characters: each is its own token
    if ((c >= 0xE4 && c <= 0xE9) ||  // CJK Unified Ideographs (UTF-8: E4-E9)
        (c >= 0xF0 && c <= 0xF4)) {  // CJK Extension B+ (UTF-8: F0-F4)
      // Find the end of this UTF-8 sequence
      size_t j = i;
      while (j < n && (text[j] & 0xC0) == 0x80) {
        j++;
      }
      flush(j);
      i = j;
      continue;
    }
    // Punctuation: standalone token
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
      // Whitespace: include with preceding char if any
      if (i > start) {
        flush(i);
      }
      // Consume all whitespace
      while (i < n && (text[i] == ' ' || text[i] == '\t' ||
                       text[i] == '\n' || text[i] == '\r')) {
        i++;
      }
      start = i;
      continue;
    }
    // Apostrophe contractions: 's, 't, 're, 've, 'm, 'll, 'd
    if (c == '\'' && i + 1 < n) {
      char next = text[i + 1];
      if (next == 's' || next == 't' || next == 'd' ||
          (next == 'r' && i + 2 < n && text[i + 2] == 'e') ||
          (next == 'v' && i + 2 < n && text[i + 2] == 'e') ||
          (next == 'm') ||
          (next == 'l' && i + 2 < n && text[i + 2] == 'l')) {
        // Include the apostrophe with the following letters
        i += 2;
        if ((next == 'r' || next == 'v' || next == 'l') && i < n) {
          i++;
        }
        continue;
      }
    }
    // Regular character: continue the current piece
    i++;
  }
  flush(n);
  return pieces;
}
// ---------------------------------------------------------------------------
// bpe_encode_piece - apply BPE merges to a single piece
// ---------------------------------------------------------------------------
std::string StrataBpe::bpe_encode_piece(const std::string &piece) const {
  if (piece.size() <= 1) {
    return piece;
  }
  // Represent the piece as a list of characters
  std::vector<std::string> chars;
  for (size_t i = 0; i < piece.size(); ) {
    // Handle multi-byte UTF-8 characters
    unsigned char c = piece[i];
    size_t len = 1;
    if ((c & 0x80) == 0x00) {
      len = 1;
    } else if ((c & 0xE0) == 0xC0) {
      len = 2;
    } else if ((c & 0xF0) == 0xE0) {
      len = 3;
    } else if ((c & 0xF8) == 0xF0) {
      len = 4;
    }
    chars.push_back(piece.substr(i, len));
    i += len;
  }
  // Repeatedly apply the highest-priority merge
  while (chars.size() > 1) {
    int32_t best_rank = INT32_MAX;
    size_t best_idx = 0;
    for (size_t i = 0; i + 1 < chars.size(); ++i) {
      auto it = _merge_rank.find({chars[i], chars[i + 1]});
      if (it != _merge_rank.end() && it->second < best_rank) {
        best_rank = it->second;
        best_idx = i;
      }
    }
    if (best_rank == INT32_MAX) {
      break; // no more merges applicable
    }
    // Apply the merge
    std::string merged = chars[best_idx] + chars[best_idx + 1];
    chars.erase(chars.begin() + best_idx, chars.begin() + best_idx + 2);
    chars.insert(chars.begin() + best_idx, merged);
  }
  // Join the remaining characters
  std::string result;
  for (const auto &c : chars) {
    result += c;
  }
  return result;
}
// ---------------------------------------------------------------------------
// encode
// ---------------------------------------------------------------------------
std::vector<int32_t> StrataBpe::encode(const std::string &text) const {
  std::vector<int32_t> tokens;
  auto pieces = pretokenize(text);
  // Diagnostics: log piece count and first few
  {
    std::string first_pieces;
    for (size_t i = 0; i < pieces.size() && i < 8; ++i) {
      if (i > 0) { first_pieces += " | "; }
      first_pieces += "\"" + pieces[i] + "\"";
    }
    log_write(LEVEL_INFO, "strata_bpe",
              "encode: text=%zu bytes, %zu pieces, first=[%s]",
              text.size(), pieces.size(), first_pieces.c_str());
  }
  int diag_count = 0;
  for (const auto &piece : pieces) {
    if (piece.empty()) {
      continue;
    }
    // Try the whole piece first
    std::string encoded = bpe_encode_piece(piece);
    auto it = _token_to_id.find(encoded);
    if (diag_count < 5) {
      log_write(LEVEL_INFO, "strata_bpe",
                "encode[%d]: piece=\"%s\" encoded=\"%s\" found=%s id=%d",
                diag_count, piece.c_str(), encoded.c_str(),
                (it != _token_to_id.end()) ? "yes" : "no",
                (it != _token_to_id.end()) ? it->second : -1);
      ++diag_count;
    }
    if (it != _token_to_id.end()) {
      tokens.push_back(it->second);
    } else {
      // Fallback: encode character by character
      for (size_t i = 0; i < piece.size(); ) {
        unsigned char c = piece[i];
        size_t len = 1;
        if ((c & 0x80) == 0x00) {
          len = 1;
        } else if ((c & 0xE0) == 0xC0) {
          len = 2;
        } else if ((c & 0xF0) == 0xE0) {
          len = 3;
        } else if ((c & 0xF8) == 0xF0) {
          len = 4;
        }
        std::string ch = piece.substr(i, len);
        auto cit = _token_to_id.find(ch);
        if (diag_count < 10) {
          log_write(LEVEL_INFO, "strata_bpe",
                    "encode fallback[%d]: ch=\"%s\" found=%s id=%d",
                    diag_count, ch.c_str(),
                    (cit != _token_to_id.end()) ? "yes" : "no",
                    (cit != _token_to_id.end()) ? cit->second : -1);
          ++diag_count;
        }
        if (cit != _token_to_id.end()) {
          tokens.push_back(cit->second);
        }
        i += len;
      }
    }
  }
  // Diagnostics: log token summary
  {
    int32_t min_id = (tokens.empty()) ? -1 : tokens[0];
    int32_t max_id = (tokens.empty()) ? -1 : tokens[0];
    for (auto id : tokens) {
      if (id < min_id) { min_id = id; }
      if (id > max_id) { max_id = id; }
    }
    log_write(LEVEL_INFO, "strata_bpe",
              "encode: result %zu tokens, min_id=%d max_id=%d",
              tokens.size(), min_id, max_id);
  }
  return tokens;
}
// ---------------------------------------------------------------------------
// decode
// ---------------------------------------------------------------------------
std::string StrataBpe::decode(const int32_t *tokens, size_t n) const {
  std::string result;
  for (size_t i = 0; i < n; ++i) {
    int32_t id = tokens[i];
    if (id >= 0 && static_cast<size_t>(id) < _id_to_token.size()) {
      result += _id_to_token[id];
    }
  }
  return result;
}
std::string StrataBpe::decode_token(int32_t id) const {
  if (id >= 0 && static_cast<size_t>(id) < _id_to_token.size()) {
    return _id_to_token[id];
  }
  return "";
}
