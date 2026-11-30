// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include <array>
#include <cstdint>
#include <cstring>
#include <string>

#include "sha1.h"

static inline uint32_t rotl(uint32_t v, int n) {
  return (v << n) | (v >> (32 - n));
}

static void process_block(const uint8_t *block, uint32_t h[5]) {
  uint32_t w[80];
  for (int i = 0; i < 16; ++i) {
    w[i] = (uint32_t(block[i * 4])     << 24)
      | (uint32_t(block[i * 4 + 1]) << 16)
      | (uint32_t(block[i * 4 + 2]) << 8)
      | (uint32_t(block[i * 4 + 3]));
  }
  for (int i = 16; i < 80; ++i) {
    w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
  }
  uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
  for (int i = 0; i < 80; ++i) {
    uint32_t f, k;
    if      (i < 20) { f = (b & c) | (~b & d);          k = 0x5A827999u; }
    else if (i < 40) { f = b ^ c ^ d;                   k = 0x6ED9EBA1u; }
    else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
    else             { f = b ^ c ^ d;                   k = 0xCA62C1D6u; }
    uint32_t temp = rotl(a, 5) + f + e + k + w[i];
    e = d;  d = c;  c = rotl(b, 30);  b = a;  a = temp;
  }
  h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}

namespace sha1 {

  std::array<uint8_t, 20> hash(const std::string &input) {
    uint32_t h[5] = {
      0x67452301u, 0xEFCDAB89u, 0x98BADCFEu,
      0x10325476u, 0xC3D2E1F0u
    };

    // Process full 64-byte blocks
    size_t full_blocks = input.size() / 64;
    for (size_t i = 0; i < full_blocks; ++i) {
      process_block(reinterpret_cast<const uint8_t *>(input.data()) + i * 64, h);
    }

    // Handle remaining bytes with padding
    size_t remaining = input.size() % 64;
    uint8_t tail[128] = {0};
    std::memcpy(tail,
                reinterpret_cast<const uint8_t *>(input.data()) + full_blocks * 64,
                remaining);
    tail[remaining] = 0x80;

    // If remaining + 1 > 56, we need an extra block
    size_t pad_len = (remaining < 56) ? 56 : 120;
    uint64_t bit_len = static_cast<uint64_t>(input.size()) * 8;
    for (int i = 0; i < 8; ++i) {
      tail[pad_len - 1 + i] = uint8_t((bit_len >> (8 * (7 - i))) & 0xFF);
    }

    process_block(tail, h);
    if (pad_len == 120) {
      process_block(tail + 64, h);
    }

    std::array<uint8_t, 20> digest{};
    for (int i = 0; i < 5; ++i) {
      digest[i * 4]     = uint8_t((h[i] >> 24) & 0xFF);
      digest[i * 4 + 1] = uint8_t((h[i] >> 16) & 0xFF);
      digest[i * 4 + 2] = uint8_t((h[i] >> 8)  & 0xFF);
      digest[i * 4 + 3] = uint8_t(h[i] & 0xFF);
    }
    return digest;
  }

}
