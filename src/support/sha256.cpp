#include "sha256.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>
#include <stdexcept>

#if defined(__ARM_FEATURE_SHA2) && defined(__ARM_NEON) && !defined(__ARM_BIG_ENDIAN)
#include <arm_neon.h>
#endif

namespace glyphometry::detail {
namespace {
using Word = std::uint32_t;

constexpr std::array<Word, 64> constants{
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
    0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
    0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

void compress(std::array<Word, 8> &state,
              std::span<const std::uint8_t, 64> block) {
#if defined(__ARM_FEATURE_SHA2) && defined(__ARM_NEON) && !defined(__ARM_BIG_ENDIAN)
  // Four rounds per instruction pair. The schedule is a rolling window
  // of sixteen big-endian words. Both halves use the old abcd state.
  const auto lo = vld1q_u32(state.data());
  const auto hi = vld1q_u32(state.data() + 4);
  auto abcd = lo, efgh = hi;
  uint32x4_t w[4];
  for (unsigned i = 0; i < 4; ++i)
    w[i] = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(block.data() + 16 * i)));
  for (unsigned i = 0; i < 16; ++i) {
    auto &words = w[i % 4];
    if (i >= 4) {
      const auto partial = vsha256su0q_u32(words, w[(i + 1) % 4]);
      words = vsha256su1q_u32(partial, w[(i + 2) % 4], w[(i + 3) % 4]);
    }
    const auto wk = vaddq_u32(words, vld1q_u32(constants.data() + 4 * i));
    const auto prior = abcd;
    abcd = vsha256hq_u32(abcd, efgh, wk);
    efgh = vsha256h2q_u32(efgh, prior, wk);
  }
  vst1q_u32(state.data(), vaddq_u32(lo, abcd));
  vst1q_u32(state.data() + 4, vaddq_u32(hi, efgh));
#else
  std::array<Word, 64> words{};
  for (std::size_t i = 0; i < 16; ++i) {
    for (auto byte : block.subspan(4 * i, 4))
      words[i] = (words[i] << 8) | byte;
  }
  for (std::size_t i = 16; i < words.size(); ++i) {
    const Word x = words[i - 15], y = words[i - 2];
    const Word s0 = std::rotr(x, 7) ^ std::rotr(x, 18) ^ (x >> 3);
    const Word s1 = std::rotr(y, 17) ^ std::rotr(y, 19) ^ (y >> 10);
    words[i] = words[i - 16] + s0 + words[i - 7] + s1;
  }

  auto [a, b, c, d, e, f, g, h] = state;
  for (std::size_t i = 0; i < words.size(); ++i) {
    const Word sum1 = std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25);
    const Word choose = (e & f) ^ (~e & g);
    const Word first = h + sum1 + choose + constants[i] + words[i];
    const Word sum0 = std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22);
    const Word majority = (a & b) ^ (a & c) ^ (b & c);
    h = g;
    g = f;
    f = e;
    e = d + first;
    d = c;
    c = b;
    b = a;
    a = first + sum0 + majority;
  }
  const std::array<Word, 8> final{a, b, c, d, e, f, g, h};
  for (std::size_t i = 0; i < state.size(); ++i)
    state[i] += final[i];
#endif
}
} // namespace

std::string sha256(std::span<const std::uint8_t> input) {
  if (input.size() > std::numeric_limits<std::uint64_t>::max() / 8)
    throw std::length_error("Input too long for SHA-256");
  const auto bit_count = static_cast<std::uint64_t>(input.size()) * 8;
  std::array<Word, 8> state{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                            0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  while (input.size() >= 64) {
    compress(state, input.first<64>());
    input = input.subspan(64);
  }
  std::array<std::uint8_t, 64> tail{};
  std::copy(input.begin(), input.end(), tail.begin());
  tail[input.size()] = 0x80;
  if (input.size() >= 56) {
    compress(state, tail);
    tail.fill(0);
  }
  for (unsigned i = 0; i < 8; ++i)
    tail[63 - i] = static_cast<std::uint8_t>(bit_count >> (8 * i));
  compress(state, tail);

  constexpr char digits[] = "0123456789abcdef";
  std::string result;
  result.reserve(64);
  for (Word word : state)
    for (int shift = 28; shift >= 0; shift -= 4)
      result.push_back(digits[(word >> shift) & 15]);
  return result;
}
} // namespace glyphometry::detail
