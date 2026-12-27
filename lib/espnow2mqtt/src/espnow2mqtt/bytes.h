#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "espnow2mqtt/error.h"

namespace e2m {

using Bytes = std::vector<uint8_t>;

constexpr size_t kMaxString = 63;

static_assert(std::numeric_limits<float>::is_iec559 && sizeof(float) == 4);

class ByteView {
 public:
  constexpr ByteView() = default;
  constexpr ByteView(const uint8_t* data, size_t size) : data_(data), size_(size) {}
  ByteView(const Bytes& bytes) : data_(bytes.data()), size_(bytes.size()) {}
  template <size_t N>
  constexpr ByteView(const std::array<uint8_t, N>& bytes) : data_(bytes.data()), size_(N) {}

  constexpr const uint8_t* data() const { return data_; }
  constexpr size_t size() const { return size_; }
  constexpr bool empty() const { return size_ == 0; }
  constexpr const uint8_t* begin() const { return data_; }
  constexpr const uint8_t* end() const { return data_ + size_; }

  constexpr ByteView first(size_t n) const { return {data_, std::min(n, size_)}; }
  constexpr ByteView skip(size_t n) const {
    n = std::min(n, size_);
    return {data_ + n, size_ - n};
  }

 private:
  const uint8_t* data_ = nullptr;
  size_t size_ = 0;
};

// Reads little-endian fields. A read past the end, or a string longer than
// kMaxString, latches the first error and returns zero values from then on.
class Reader {
 public:
  explicit Reader(ByteView in) : in_(in) {}

  uint8_t u8() {
    const uint8_t* p = take(1);
    return p ? p[0] : 0;
  }

  uint16_t u16() {
    const uint8_t* p = take(2);
    return p ? static_cast<uint16_t>(p[0] | p[1] << 8) : 0;
  }

  uint32_t u32() {
    const uint8_t* p = take(4);
    if (!p) return 0;
    return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 |
           static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
  }

  float f32() {
    uint32_t bits = u32();
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
  }

  template <size_t N>
  std::array<uint8_t, N> array() {
    std::array<uint8_t, N> out{};
    if (const uint8_t* p = take(N)) std::copy(p, p + N, out.begin());
    return out;
  }

  std::string str() {
    uint8_t size = u8();
    if (size > kMaxString) {
      fail(Error::BadString);
      return {};
    }
    const uint8_t* p = take(size);
    return p ? std::string(reinterpret_cast<const char*>(p), size) : std::string();
  }

  ByteView bytes(size_t size) {
    const uint8_t* p = take(size);
    return p ? ByteView(p, size) : ByteView();
  }

  ByteView rest() {
    ByteView out = failed() ? ByteView() : in_.skip(pos_);
    pos_ = in_.size();
    return out;
  }

  bool failed() const { return error_.has_value(); }
  bool at_end() const { return pos_ == in_.size(); }
  size_t left() const { return in_.size() - pos_; }

  Result<void> status() const { return error_ ? Result<void>(*error_) : Result<void>(); }

  Result<void> finish() const {
    if (error_) return *error_;
    if (pos_ != in_.size()) return Error::TrailingBytes;
    return {};
  }

 private:
  const uint8_t* take(size_t n) {
    if (failed() || in_.size() - pos_ < n) {
      fail(Error::Truncated);
      return nullptr;
    }
    const uint8_t* p = in_.data() + pos_;
    pos_ += n;
    return p;
  }

  void fail(Error error) {
    if (!error_) error_ = error;
  }

  ByteView in_;
  size_t pos_ = 0;
  std::optional<Error> error_;
};

// Writes little-endian fields up to a fixed capacity. Going past the capacity
// latches TooLarge, and a string longer than kMaxString latches BadString.
class Writer {
 public:
  explicit Writer(size_t capacity) : capacity_(capacity) {}

  // For a caller that knows how much it writes, so that the bytes are allocated once.
  void reserve(size_t size) { out_.reserve(std::min(size, capacity_)); }

  void u8(uint8_t v) { put({v}); }
  void u16(uint16_t v) { put({static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8)}); }
  void u32(uint32_t v) {
    put({static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v >> 16),
         static_cast<uint8_t>(v >> 24)});
  }

  void f32(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    u32(bits);
  }

  void bytes(ByteView v) {
    if (!room(v.size())) return;
    out_.insert(out_.end(), v.begin(), v.end());
  }

  void str(std::string_view s) {
    if (s.size() > kMaxString) {
      fail(Error::BadString);
      return;
    }
    u8(static_cast<uint8_t>(s.size()));
    bytes(ByteView(reinterpret_cast<const uint8_t*>(s.data()), s.size()));
  }

  ByteView written() const { return out_; }

  Result<Bytes> finish() && {
    if (error_) return *error_;
    return std::move(out_);
  }

 private:
  void put(std::initializer_list<uint8_t> v) {
    if (!room(v.size())) return;
    out_.insert(out_.end(), v.begin(), v.end());
  }

  bool room(size_t n) {
    if (error_ || capacity_ - out_.size() < n) {
      fail(Error::TooLarge);
      return false;
    }
    return true;
  }

  void fail(Error error) {
    if (!error_) error_ = error;
  }

  Bytes out_;
  size_t capacity_;
  std::optional<Error> error_;
};

inline uint32_t crc32(ByteView bytes) {
  // For four bits at a time, of the polynomial that zlib uses
  static constexpr uint32_t kTable[16] = {
      0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4,
      0x4db26158, 0x5005713c, 0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c,
      0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c};
  uint32_t crc = ~0u;
  for (uint8_t byte : bytes) {
    crc ^= byte;
    crc = crc >> 4 ^ kTable[crc & 15];
    crc = crc >> 4 ^ kTable[crc & 15];
  }
  return ~crc;
}

}  // namespace e2m
