#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <type_traits>

#include "espnow2mqtt/toolchain.h"

namespace e2m {

// One erasable sector of flash. Offsets and sizes are in bytes and multiples
// of 4. A write can only follow an erase of the same bytes.
class FlashSector {
 public:
  static constexpr size_t kSize = 4096;

  virtual bool read(size_t offset, uint32_t* data, size_t size) = 0;
  virtual bool write(size_t offset, const uint32_t* data, size_t size) = 0;
  virtual bool erase() = 0;

 protected:
  ~FlashSector() = default;
};

// Keeps the newest T in one sector, for a chip without a file system or NVS.
// Each save goes to the next free place, so the sector is erased only when it
// is full. A power loss during a save leaves the value from before. During an
// erase, it leaves none: a reader then sees a new device.
template <class T>
class FlashLog {
  static_assert(std::is_trivially_copyable_v<T> && sizeof(T) % 4 == 0);

 public:
  static constexpr size_t kRecordSize = sizeof(T) + 8;
  static constexpr size_t kRecords = FlashSector::kSize / kRecordSize;

  explicit FlashLog(FlashSector& sector) : sector_(sector) {}

  // T{} if there is none, nullopt if the flash can't be read.
  std::optional<T> load() {
    T newest{};
    size_t used = 0;
    free_.reset();
    for (size_t i = 0; i < kRecords; ++i) {
      Record record;
      if (!sector_.read(i * kRecordSize, record.data(), kRecordSize)) return std::nullopt;
      if (is_blank(record)) continue;
      used = i + 1;
      if (is_valid(record)) std::memcpy(static_cast<void*>(&newest), record.data() + 1, sizeof newest);
    }
    free_ = used;
    return newest;
  }

  bool save(const T& value) {
    if (!free_ && !load()) return false;
    Record record;
    record.front() = kMark;
    std::memcpy(record.data() + 1, &value, sizeof value);
    record.back() = check_of(record);
    if (*free_ == kRecords) {
      if (!sector_.erase()) return false;
      free_ = 0;
    }
    const size_t offset = *free_ * kRecordSize;
    ++*free_;
    Record written;
    return sector_.write(offset, record.data(), kRecordSize) &&
           sector_.read(offset, written.data(), kRecordSize) && written == record;
  }

 private:
  using Record = std::array<uint32_t, kRecordSize / 4>;

  // Another size of T is another library version, whose value can't be used.
  static constexpr uint32_t kMark = 0xE2D10000 | sizeof(T);

  static bool is_blank(const Record& record) {
    for (const uint32_t word : record) {
      if (word != UINT32_MAX) return false;
    }
    return true;
  }
  static bool is_valid(const Record& record) {
    return record.front() == kMark && record.back() == check_of(record);
  }

  // CRC-32 of everything before the last word.
  static uint32_t check_of(const Record& record) {
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i + 1 < record.size(); ++i) {
      crc ^= record[i];
      for (int bit = 0; bit < 32; ++bit) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320 : 0);
    }
    return ~crc;
  }

  FlashSector& sector_;
  std::optional<size_t> free_;  // the place after the last used one, once known
};

}  // namespace e2m
