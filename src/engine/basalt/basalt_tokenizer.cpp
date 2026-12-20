// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// basalt_tokenizer.cpp - Basalt tokenizer wrapper implementation
#include "basalt_tokenizer.h"

namespace hali {

#if HALI_HAVE_BASALT

#include <basalt/program/tokenizer.hpp>
#include <basalt/core/model_file.hpp>

// Pretokenizer function declarations from Basalt
namespace basalt::program {
  void pretok_qwen35(const char* text, size_t size, std::vector<size_t>& ends);
  void pretok_glm4(const char* text, size_t size, std::vector<size_t>& ends);
  void pretok_cased(const char* text, size_t size, std::vector<size_t>& ends);
}

struct BasaltTokenizer::Impl {
  std::unique_ptr<basalt::program::Tokenizer> tok;
  
  static basalt::program::Tokenizer::PreTokenize get_pretok_fn(PretokType type) {
    switch (type) {
      case PretokType::QWEN35: return basalt::program::pretok_qwen35;
      case PretokType::GLM4: return basalt::program::pretok_glm4;
      case PretokType::CASED: return basalt::program::pretok_cased;
      default: return nullptr;
    }
  }
};

BasaltTokenizer::BasaltTokenizer() : impl_(std::make_unique<Impl>()) {}
BasaltTokenizer::~BasaltTokenizer() = default;

bool BasaltTokenizer::load(const std::string &pack_path, PretokType pretok) {
  pretok_ = pretok;
  basalt::core::FileRange range;
  range.path = pack_path;
  
  auto read_table = [&](const std::string &name, std::string &out) -> bool {
    range.name = name;
    if (!basalt::core::read_range(range, out)) {
      error_ = "Failed to read " + name + ": " + range.error;
      return false;
    }
    return true;
  };
  
  std::string vocab_json, merges_txt, types_json;
  if (!read_table("tokenizer/vocab.json", vocab_json)) return false;
  if (!read_table("tokenizer/merges.txt", merges_txt)) return false;
  if (!read_table("tokenizer/token_type.json", types_json)) return false;
  
  return load_tables(vocab_json, merges_txt, types_json, pretok);
}

bool BasaltTokenizer::load_tables(const std::string &vocab_json,
                                   const std::string &merges_txt,
                                   const std::string &types_json,
                                   PretokType pretok) {
  pretok_ = pretok;
  impl_->tok = std::make_unique<basalt::program::Tokenizer>();
  
  auto fn = Impl::get_pretok_fn(pretok);
  if (fn) impl_->tok->set_pretokenize(fn);
  
  if (!impl_->tok->load(vocab_json, merges_txt, types_json, error_)) {
    impl_->tok.reset();
    return false;
  }
  return true;
}

bool BasaltTokenizer::loaded() const {
  return impl_ && impl_->tok && impl_->tok->loaded();
}

bool BasaltTokenizer::encode(const std::string &text, std::vector<int32_t> &out, bool parse_special) {
  if (!loaded()) { error_ = "Tokenizer not loaded"; return false; }
  std::vector<basalt::program::Tokenizer::Span> plain;
  std::vector<size_t> cuts;
  out.clear();
  return impl_->tok->encode(text, parse_special, plain, cuts, out, error_);
}

std::string BasaltTokenizer::decode(const std::vector<int32_t> &ids) const {
  if (!loaded()) return "";
  std::string result;
  for (int32_t id : ids) {
    if (id >= 0) result.append(impl_->tok->token_bytes(id));
  }
  return result;
}

size_t BasaltTokenizer::vocab_size() const {
  return loaded() ? impl_->tok->vocab_size() : 0;
}

bool BasaltTokenizer::is_special(int32_t id) const {
  return loaded() && impl_->tok->is_special(id);
}

std::string BasaltTokenizer::token_bytes(int32_t id) const {
  return loaded() ? impl_->tok->token_bytes(id) : "";
}

#else  // !HALI_HAVE_BASALT - stub implementation

struct BasaltTokenizer::Impl {};

BasaltTokenizer::BasaltTokenizer() : impl_(std::make_unique<Impl>()) {}
BasaltTokenizer::~BasaltTokenizer() = default;

bool BasaltTokenizer::load(const std::string &, PretokType) {
  error_ = "Basalt tokenizer not available (HALI_BASALT=OFF)";
  return false;
}

bool BasaltTokenizer::load_tables(const std::string &, const std::string &, const std::string &, PretokType) {
  error_ = "Basalt tokenizer not available (HALI_BASALT=OFF)";
  return false;
}

bool BasaltTokenizer::loaded() const { return false; }

bool BasaltTokenizer::encode(const std::string &, std::vector<int32_t> &, bool) {
  error_ = "Basalt tokenizer not available (HALI_BASALT=OFF)";
  return false;
}

std::string BasaltTokenizer::decode(const std::vector<int32_t> &) const { return ""; }
size_t BasaltTokenizer::vocab_size() const { return 0; }
bool BasaltTokenizer::is_special(int32_t) const { return false; }
std::string BasaltTokenizer::token_bytes(int32_t) const { return ""; }

#endif  // HALI_HAVE_BASALT

}  // namespace hali