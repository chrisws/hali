#include <cassert>
#include <iostream>
#include <string>

#include <openssl/sha.h>
#include "sha1.h"

using namespace std;

// ── helpers ────────────────────────────────────────────────────────────────

static std::string to_hex(const uint8_t *data, size_t len) {
  static constexpr char H[] = "0123456789abcdef";
  std::string out;
  out.reserve(len * 2);
  for (size_t i = 0; i < len; ++i) {
    out += H[data[i] >> 4];
    out += H[data[i] & 0x0F];
  }
  return out;
}

static std::string sha1_hex(const std::string &input) {
  auto digest = sha1::hash(input);
  return to_hex(digest.data(), digest.size());
}

static std::string sha1_hex_openssl(const std::string &input) {
  unsigned char d[SHA_DIGEST_LENGTH];
  SHA1(reinterpret_cast<const unsigned char *>(input.data()), input.size(), d);
  return to_hex(d, SHA_DIGEST_LENGTH);
}

// Compare our SHA-1 against OpenSSL for a given input.
static void check(const std::string &input, const char *label) {
  std::string ours  = sha1_hex(input);
  std::string ref   = sha1_hex_openssl(input);
  if (ours != ref) {
    std::cerr << "SHA1 MISMATCH [" << label << "]\n"
              << "  input len : " << input.size() << "\n"
              << "  ours      : " << ours << "\n"
              << "  openssl   : " << ref << "\n";
    assert(false && "SHA1 mismatch");
  }
}

// Compare against a known FIPS 180-1 hex digest.
static void check_known(const std::string &input, const char *expected_hex,
                        const char *label) {
  std::string ours = sha1_hex(input);
  if (ours != expected_hex) {
    std::cerr << "SHA1 KNOWN-VECTOR FAIL [" << label << "]\n"
              << "  input len : " << input.size() << "\n"
              << "  ours      : " << ours << "\n"
              << "  expected  : " << expected_hex << "\n";
    assert(false && "SHA1 known-vector failure");
  }
}

// ── test ───────────────────────────────────────────────────────────────────

void sha1_test() {
  // FIPS 180-1 standard test vectors
  check_known("",
    "da39a3ee5e6b4b0d3255bfef95601890afd80709", "empty");
  check_known("a",
    "86f7e437faa5a7cef18d09309b7ec785a77dc83d", "single char");
  check_known("abc",
    "a9993e364706816aba3e25717850c26c9cd0d89d", "abc");
  check_known("abcdefghijklmnopqrstuvwxyz",
    "f3c908857a7df249919eedc51f86986486631291", "26 chars");
  check_known("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
    "248d6a61d20638b8e5f0c97678defd1a028ddc36", "80 chars");
  check_known(
    "abcdefghijklmnopqrstuvwxyz0123456789"
    "abcdefghijklmnopqrstuvwxyz0123456789"
    "abcdefghijklmnopqrstuvwxyz0123456789"
    "abcdefghijklmnopqrstuvwxyz0123456789",
    "d34d69aa82c2b9afea99aa5e2ed626a14e838211", "100 chars");

  // Padding boundary edge cases — these are the lengths where the
  // off-by-one in the 8-byte bit-length placement is most visible.
  //
  //   len 55 → remaining=55, 0x80 at [55], length at [56..63]
  //   len 56 → remaining=56, 0x80 at [56], needs extra block
  //   len 63 → remaining=63, 0x80 at [63], needs extra block
  //   len 64 → remaining=0,  full block + 0x80 at [0]
  //   len 119→ remaining=55, second block padding
  //   len 120→ remaining=56, second block boundary
  for (size_t len : {55, 56, 57, 63, 64, 65, 119, 120, 121}) {
    std::string input(len, 'x');
    check(input, ("len=" + to_string(len)).c_str());
  }

  // WebSocket accept-key round-trip (the original use case)
  static constexpr char WS_GUID[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
  for (const std::string &key : {"12345", "dGhlIHNhbXBsZSBub25jZQ==", ""}) {
    std::string concat = key + WS_GUID;
    check(concat, ("ws-key len=" + to_string(concat.size())).c_str());
  }

  // Security-audit sentinel input (sandbox_path + SALT).
  // Regression guard: the off-by-one padding bug produced a different
  // digest at this length, invalidating the audit marker.
  {
    std::string sentinel = "/home/chrisws/src/hali"
                          "hali-sec-audit-v1-2026";
    check(sentinel, "sec-audit sentinel");
  }
}