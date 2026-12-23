#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>

#include "espnow2mqtt/bytes.h"

namespace e2m {

inline constexpr std::string_view kBase64Digits =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

inline std::string to_base64(ByteView bytes) {
  std::string out;
  out.reserve((bytes.size() + 2) / 3 * 4);
  for (size_t i = 0; i < bytes.size(); i += 3) {
    const ByteView group = bytes.skip(i).first(3);
    uint32_t bits = 0;
    for (size_t j = 0; j < 3; ++j) bits = bits << 8 | (j < group.size() ? group.data()[j] : 0u);
    for (size_t j = 0; j < 4; ++j) {
      out += j <= group.size() ? kBase64Digits[bits >> (18 - 6 * j) & 63] : '=';
    }
  }
  return out;
}

// Accepts exactly what to_base64() returns. BadValue for anything else.
inline Result<Bytes> from_base64(std::string_view text) {
  Bytes out;
  out.reserve(text.size() / 4 * 3);
  uint32_t bits = 0;
  size_t digits = 0;
  for (char c : text.substr(0, text.find('='))) {
    const size_t digit = kBase64Digits.find(c);
    if (digit == kBase64Digits.npos) return Error::BadValue;
    bits = bits << 6 | static_cast<uint32_t>(digit);
    if (const size_t place = digits++ % 4; place > 0) {
      out.push_back(static_cast<uint8_t>(bits >> (6 - 2 * place)));
    }
  }
  // The rest is the padding, and the unused bits in front of it are zero.
  if (to_base64(out) != text) return Error::BadValue;
  return out;
}

}  // namespace e2m
