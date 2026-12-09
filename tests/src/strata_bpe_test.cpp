// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#include <iostream>
#include <cassert>
#include <string>
#include <fstream>
#include <filesystem>
#include "strata/strata_bpe.h"
using namespace std;
#define RUN_TEST(name) do {                         \
    std::cout << "Running " << #name << "... ";     \
    try { name(); std::cout << "PASSED\n"; }        \
    catch (const std::exception& e) {               \
      std::cout << "FAILED: " << e.what() << "\n";  \
    }                                               \
  } while(0)
namespace fs = std::filesystem;
// ---------------------------------------------------------------------------
// Helper: create a minimal tokenizer directory
// ---------------------------------------------------------------------------
static string create_test_tokenizer() {
  string dir = "/tmp/hali_test_tokenizer";
  fs::create_directories(dir);
  // Minimal vocab: a few single chars + one merged token
  {
    ofstream f(dir + "/vocab.json");
    f << R"({
      "a": 0,
      "b": 1,
      "c": 2,
      "ab": 3,
      "abc": 4,
      " ": 5,
      "hello": 6,
      "world": 7,
      "h": 8,
      "e": 9,
      "l": 10,
      "o": 11,
      "w": 12,
      "r": 13,
      "d": 14
    })";
    f.close();
  }
  // Minimal merges: a+b -> ab, ab+c -> abc
  {
    ofstream f(dir + "/merges.txt");
    f << "#version: 0.2\n";
    f << "a b\n";
    f << "ab c\n";
    f.close();
  }
  return dir;
}
static void cleanup_test_tokenizer() {
  fs::remove_all("/tmp/hali_test_tokenizer");
}
// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------
static void test_load_valid() {
  string dir = create_test_tokenizer();
  StrataBpe bpe;
  string err;
  bool ok = bpe.load(dir, err);
  assert(ok && "should load tokenizer: " + err);
  assert(bpe.n_vocab() == 15 && "should have 15 tokens");
  cleanup_test_tokenizer();
}
static void test_load_missing_dir() {
  StrataBpe bpe;
  string err;
  bool ok = bpe.load("/tmp/nonexistent_tokenizer_xyz", err);
  assert(!ok && "should fail for missing dir");
  assert(!err.empty() && "should have error message");
}
static void test_encode_single_char() {
  string dir = create_test_tokenizer();
  StrataBpe bpe;
  string err;
  assert(bpe.load(dir, err));
  auto tokens = bpe.encode("a");
  assert(tokens.size() == 1 && "should produce 1 token");
  assert(tokens[0] == 0 && "token 'a' should be id 0");
  cleanup_test_tokenizer();
}
static void test_encode_merged() {
  string dir = create_test_tokenizer();
  StrataBpe bpe;
  string err;
  assert(bpe.load(dir, err));
  // "ab" should merge to token id 3
  auto tokens = bpe.encode("ab");
  assert(tokens.size() == 1 && "should produce 1 merged token");
  assert(tokens[0] == 3 && "'ab' should be id 3");
  cleanup_test_tokenizer();
}
static void test_encode_multi_merge() {
  string dir = create_test_tokenizer();
  StrataBpe bpe;
  string err;
  assert(bpe.load(dir, err));
  // "abc" should merge a+b->ab, then ab+c->abc (id 4)
  auto tokens = bpe.encode("abc");
  assert(tokens.size() == 1 && "should produce 1 fully merged token");
  assert(tokens[0] == 4 && "'abc' should be id 4");
  cleanup_test_tokenizer();
}
static void test_decode_token() {
  string dir = create_test_tokenizer();
  StrataBpe bpe;
  string err;
  assert(bpe.load(dir, err));
  assert(bpe.decode_token(0) == "a");
  assert(bpe.decode_token(3) == "ab");
  assert(bpe.decode_token(6) == "hello");
  assert(bpe.decode_token(999) == "" && "out of range should return empty");
  cleanup_test_tokenizer();
}
static void test_decode_sequence() {
  string dir = create_test_tokenizer();
  StrataBpe bpe;
  string err;
  assert(bpe.load(dir, err));
  int32_t tokens[] = {6, 5, 7}; // "hello", " ", "world"
  string result = bpe.decode(tokens, 3);
  assert(result == "hello world" && "should decode to 'hello world'");
  cleanup_test_tokenizer();
}
static void test_encode_empty() {
  string dir = create_test_tokenizer();
  StrataBpe bpe;
  string err;
  assert(bpe.load(dir, err));
  auto tokens = bpe.encode("");
  assert(tokens.empty() && "empty string should produce no tokens");
  cleanup_test_tokenizer();
}
// ---------------------------------------------------------------------------
// Runner
// ---------------------------------------------------------------------------
void run_strata_bpe_tests() {
  std::cout << "\n=== Strata BPE Tests ===\n";
  RUN_TEST(test_load_valid);
  RUN_TEST(test_load_missing_dir);
  RUN_TEST(test_encode_single_char);
  RUN_TEST(test_encode_merged);
  RUN_TEST(test_encode_multi_merge);
  RUN_TEST(test_decode_token);
  RUN_TEST(test_decode_sequence);
  RUN_TEST(test_encode_empty);
}
