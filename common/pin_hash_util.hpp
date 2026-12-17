// SPDX-License-Identifier: GPL-3.0-or-later
/* Salted PBKDF2-HMAC-SHA256 helper for storing the optional settings PIN
 * without keeping the plaintext in config.ini. Pure C++ (no OS crypto
 * dependency) so host tests and the PS5 payload share the same code. */
#pragma once

#include "settings_util.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace ps5vol::web {

constexpr uint32_t kPinHashIterations = 4096;
constexpr size_t kPinSaltBytes = 16;
constexpr size_t kPinHashBytes = 32;
constexpr uint32_t kPinHashMaxIterations = 200000;

namespace pin_hash_detail {

inline uint32_t rotr(uint32_t x, unsigned n) {
  return (x >> n) | (x << (32 - n));
}

struct Sha256 {
  uint32_t state[8];
  uint64_t total;
  uint8_t buf[64];
  size_t buf_len;

  Sha256() { reset(); }

  void reset() {
    state[0] = 0x6a09e667u;
    state[1] = 0xbb67ae85u;
    state[2] = 0x3c6ef372u;
    state[3] = 0xa54ff53au;
    state[4] = 0x510e527fu;
    state[5] = 0x9b05688cu;
    state[6] = 0x1f83d9abu;
    state[7] = 0x5be0cd19u;
    total = 0;
    buf_len = 0;
  }

  static void transform(uint32_t state[8], const uint8_t block[64]) {
    static const uint32_t k[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu,
        0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u,
        0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u,
        0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
        0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u,
        0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
        0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu,
        0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u,
        0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u, 0x1e376c08u,
        0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu,
        0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
      w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) |
             (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
             (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
             static_cast<uint32_t>(block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
      const uint32_t s0 =
          rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
      const uint32_t s1 =
          rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
    for (int i = 0; i < 64; ++i) {
      const uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
      const uint32_t ch = (e & f) ^ (~e & g);
      const uint32_t temp1 = h + s1 + ch + k[i] + w[i];
      const uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
      const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
      const uint32_t temp2 = s0 + maj;
      h = g;
      g = f;
      f = e;
      e = d + temp1;
      d = c;
      c = b;
      b = a;
      a = temp1 + temp2;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
    state[5] += f;
    state[6] += g;
    state[7] += h;
  }

  void update(const uint8_t *data, size_t len) {
    total += len;
    if (buf_len > 0) {
      const size_t take = 64 - buf_len < len ? 64 - buf_len : len;
      std::memcpy(buf + buf_len, data, take);
      buf_len += take;
      data += take;
      len -= take;
      if (buf_len == 64) {
        transform(state, buf);
        buf_len = 0;
      }
    }
    while (len >= 64) {
      transform(state, data);
      data += 64;
      len -= 64;
    }
    if (len > 0) {
      std::memcpy(buf, data, len);
      buf_len = len;
    }
  }

  void finish(uint8_t out[32]) {
    const uint64_t bits = total * 8;
    uint8_t pad[64] = {};
    pad[0] = 0x80;
    const size_t pad_len = buf_len < 56 ? 56 - buf_len : 120 - buf_len;
    update(pad, pad_len);
    uint8_t len_be[8];
    for (int i = 0; i < 8; ++i)
      len_be[i] = static_cast<uint8_t>(bits >> (56 - i * 8));
    update(len_be, 8);
    for (int i = 0; i < 8; ++i) {
      out[i * 4] = static_cast<uint8_t>(state[i] >> 24);
      out[i * 4 + 1] = static_cast<uint8_t>(state[i] >> 16);
      out[i * 4 + 2] = static_cast<uint8_t>(state[i] >> 8);
      out[i * 4 + 3] = static_cast<uint8_t>(state[i]);
    }
  }
};

inline void sha256_bytes(const uint8_t *data, size_t len, uint8_t out[32]) {
  Sha256 h;
  h.update(data, len);
  h.finish(out);
}

inline void pbkdf2_sha256_32(const std::string &pin, const uint8_t salt[16],
                             uint32_t iterations, uint8_t out[32]) {
  uint8_t key[64] = {};
  if (pin.size() > sizeof(key)) {
    sha256_bytes(reinterpret_cast<const uint8_t *>(pin.data()), pin.size(),
                 key);
  } else if (!pin.empty()) {
    std::memcpy(key, pin.data(), pin.size());
  }
  uint8_t ipad[64], opad[64];
  for (size_t i = 0; i < sizeof(key); ++i) {
    ipad[i] = static_cast<uint8_t>(key[i] ^ 0x36);
    opad[i] = static_cast<uint8_t>(key[i] ^ 0x5c);
  }
  if (iterations == 0) iterations = 1;
  const uint8_t block_index[4] = {0, 0, 0, 1};
  uint8_t inner[32], u[32], acc[32];
  Sha256 inner_base;
  inner_base.update(ipad, sizeof(ipad));
  Sha256 outer_base;
  outer_base.update(opad, sizeof(opad));
  {
    Sha256 in = inner_base;
    in.update(salt, 16);
    in.update(block_index, sizeof(block_index));
    in.finish(inner);
    Sha256 outer = outer_base;
    outer.update(inner, sizeof(inner));
    outer.finish(u);
  }
  std::memcpy(acc, u, sizeof(acc));
  for (uint32_t j = 1; j < iterations; ++j) {
    Sha256 in = inner_base;
    in.update(u, sizeof(u));
    in.finish(inner);
    Sha256 outer = outer_base;
    outer.update(inner, sizeof(inner));
    outer.finish(u);
    for (size_t i = 0; i < sizeof(acc); ++i)
      acc[i] = static_cast<uint8_t>(acc[i] ^ u[i]);
  }
  std::memcpy(out, acc, sizeof(acc));
}

inline int hex_nibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

inline bool hex_decode(const std::string &hex, uint8_t *out, size_t out_len) {
  if (hex.size() != out_len * 2) return false;
  for (size_t i = 0; i < out_len; ++i) {
    const int hi = hex_nibble(hex[i * 2]);
    const int lo = hex_nibble(hex[i * 2 + 1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = static_cast<uint8_t>((hi << 4) | lo);
  }
  return true;
}

inline std::string bytes_to_hex(const uint8_t *data, size_t len) {
  static const char kHex[] = "0123456789abcdef";
  std::string out;
  out.resize(len * 2);
  for (size_t i = 0; i < len; ++i) {
    out[i * 2] = kHex[data[i] >> 4];
    out[i * 2 + 1] = kHex[data[i] & 0x0f];
  }
  return out;
}

} // namespace pin_hash_detail

struct ParsedPinHash {
  uint32_t iterations = 0;
  uint8_t salt[kPinSaltBytes] = {};
  uint8_t hash[kPinHashBytes] = {};
};

inline bool parse_pin_hash(const std::string &encoded, ParsedPinHash &out) {
  static const char kPrefix[] = "pbkdf2-sha256$";
  const size_t prefix_len = sizeof(kPrefix) - 1;
  if (encoded.compare(0, prefix_len, kPrefix) != 0) return false;
  const size_t iter_start = prefix_len;
  const size_t iter_end = encoded.find('$', iter_start);
  if (iter_end == std::string::npos || iter_end == iter_start) return false;
  uint32_t iterations = 0;
  for (size_t i = iter_start; i < iter_end; ++i) {
    const char c = encoded[i];
    if (c < '0' || c > '9') return false;
    const uint32_t digit = static_cast<uint32_t>(c - '0');
    if (iterations > (kPinHashMaxIterations - digit) / 10) return false;
    iterations = iterations * 10 + digit;
  }
  if (iterations == 0 || iterations > kPinHashMaxIterations) return false;
  const size_t salt_start = iter_end + 1;
  const size_t salt_end = encoded.find('$', salt_start);
  if (salt_end == std::string::npos) return false;
  const size_t hash_start = salt_end + 1;
  if (encoded.find('$', hash_start) != std::string::npos) return false;
  ParsedPinHash parsed;
  parsed.iterations = iterations;
  if (!pin_hash_detail::hex_decode(
          encoded.substr(salt_start, salt_end - salt_start), parsed.salt,
          sizeof(parsed.salt)))
    return false;
  if (!pin_hash_detail::hex_decode(encoded.substr(hash_start), parsed.hash,
                                   sizeof(parsed.hash)))
    return false;
  out = parsed;
  return true;
}

inline bool is_valid_pin_hash(const std::string &encoded) {
  ParsedPinHash parsed;
  return parse_pin_hash(encoded, parsed);
}

inline std::string encode_pin_hash(const std::string &pin,
                                   const uint8_t salt[kPinSaltBytes],
                                   uint32_t iterations = kPinHashIterations) {
  if (iterations == 0 || iterations > kPinHashMaxIterations) return {};
  uint8_t dk[kPinHashBytes];
  pin_hash_detail::pbkdf2_sha256_32(pin, salt, iterations, dk);
  return "pbkdf2-sha256$" + std::to_string(iterations) + "$" +
         pin_hash_detail::bytes_to_hex(salt, kPinSaltBytes) + "$" +
         pin_hash_detail::bytes_to_hex(dk, kPinHashBytes);
}

inline bool verify_pin_hash(const std::string &encoded,
                            const std::string &pin) {
  ParsedPinHash parsed;
  if (!parse_pin_hash(encoded, parsed)) return false;
  uint8_t actual[kPinHashBytes];
  pin_hash_detail::pbkdf2_sha256_32(pin, parsed.salt, parsed.iterations,
                                    actual);
  const std::string a(reinterpret_cast<const char *>(actual), sizeof(actual));
  const std::string b(reinterpret_cast<const char *>(parsed.hash),
                      sizeof(parsed.hash));
  return constant_time_equal(a, b);
}

/* Fast fingerprint for a short-lived post-verification cache. This is not a
 * password hash; it only avoids repeating PBKDF2 for the exact PIN already
 * verified against the current stored hash. */
inline std::string pin_verify_fingerprint(const std::string &encoded_hash,
                                          const std::string &pin) {
  static const char kTag[] = "ps5vol-pin-verify-v1";
  uint8_t digest[32];
  pin_hash_detail::Sha256 h;
  h.update(reinterpret_cast<const uint8_t *>(kTag), sizeof(kTag) - 1);
  h.update(reinterpret_cast<const uint8_t *>(encoded_hash.data()),
           encoded_hash.size());
  h.update(reinterpret_cast<const uint8_t *>(pin.data()), pin.size());
  h.finish(digest);
  return pin_hash_detail::bytes_to_hex(digest, sizeof(digest));
}

} // namespace ps5vol::web
