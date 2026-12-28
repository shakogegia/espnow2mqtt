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
// of 4. A write can only turn bits off, and an erase turns all of them on.
class FlashSector {
 public:
  static constexpr size_t kSize = 4096;

  virtual bool read(size_t offset, uint32_t* data, size_t size) = 0;
  virtual bool write(size_t offset, const uint32_t* data, size_t size) = 0;
  virtual bool erase() = 0;

 protected:
  ~FlashSector() = default;
};

// Keeps the newest T for a chip without a file system or NVS, in one sector or in two.
// Each save goes to the next free place, so a sector is erased only when it is full.
//
// A power loss during a save leaves the value from before, or the new one. With one sector, a
// power loss during an erase leaves none: a reader then sees a new device. With two, each
// save goes to both, and one is erased only while the other has the value. Then no power
// loss loses it, and neither does something else that overwrites the second sector.
template <class T>
class FlashLog {
  static_assert(std::is_trivially_copyable_v<T> && sizeof(T) % 4 == 0);

 public:
  static constexpr size_t kRecordSize = sizeof(T) + 8;
  static constexpr size_t kRecords = FlashSector::kSize / kRecordSize;

  explicit FlashLog(FlashSector& sector, FlashSector* second = nullptr)
      : copies_{Copy{&sector}, Copy{second}} {}

  // T{} if there is none, nullopt if the flash can't be read.
  std::optional<T> load() {
    forget();
    T newest{};
    if (!scan(copies_[0], newest)) return std::nullopt;
    // The first sector gets every value first, so the second one counts only if the first
    // has none. It is read then, and before a save. A device on a battery that wakes up,
    // reports and sleeps again reads one sector.
    if (!copies_[0].has_value && !scan(copies_[1], newest)) return std::nullopt;
    return newest;
  }

  // Whether the last load() found a value. A save is one too.
  bool has_value() const { return copies_[0].has_value || copies_[1].has_value; }

  bool save(const T& value) {
    T unused;
    if (!copies_[0].known && !load()) return false;
    if (!copies_[1].known && !scan(copies_[1], unused)) return false;
    Record record;
    record.front() = kMark;
    std::memcpy(record.data() + 1, &value, sizeof value);
    record.back() = check_of(record);

    // A sector is erased only while the other one has a value: the one from before, or this
    // one. So the first sector waits for the second one if it is full.
    Copy& first = copies_[0];
    Copy& second = copies_[1];
    const bool first_waits =
        second.sector != nullptr && first.has_value && first.used == kRecords;
    const bool ok = first_waits ? add(second, record) && add(first, record)
                                : add(first, record) &&
                                      (second.sector == nullptr || add(second, record));
    if (!ok) forget();
    return ok;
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

  struct Copy {
    FlashSector* sector;
    bool known = false;      // whether the rest says what the sector has
    size_t used = 0;         // the place after the last one that isn't blank
    bool has_value = false;  // in a record that can be read
  };

  void forget() {
    for (Copy& copy : copies_) copy = Copy{copy.sector};
  }

  // Leaves `newest` as it is if the sector has no value.
  bool scan(Copy& copy, T& newest) {
    copy = Copy{copy.sector};
    if (copy.sector == nullptr) return true;
    for (size_t i = 0; i < kRecords; ++i) {
      Record record;
      if (!copy.sector->read(i * kRecordSize, record.data(), kRecordSize)) return false;
      if (is_blank(record)) continue;
      copy.used = i + 1;
      if (!is_valid(record)) continue;
      copy.has_value = true;
      std::memcpy(static_cast<void*>(&newest), record.data() + 1, sizeof newest);
    }
    copy.known = true;
    return true;
  }

  bool add(Copy& copy, const Record& record) {
    // Something else's data, or what a power loss left of an erase
    const bool unusable = !copy.has_value && copy.used != 0;
    if ((unusable || copy.used == kRecords) && !clear(copy)) return false;
    const size_t offset = copy.used * kRecordSize;
    ++copy.used;
    Record written;
    if (!copy.sector->write(offset, record.data(), kRecordSize) ||
        !copy.sector->read(offset, written.data(), kRecordSize) || written != record) {
      return false;
    }
    copy.has_value = true;
    return true;
  }

  // A power loss during an erase can leave anything, also an old value that looks whole and
  // would come back. So the values are overwritten first, the newest one last. A flash that
  // refuses that still gets its erase.
  bool clear(Copy& copy) {
    copy.has_value = false;
    const std::array<uint32_t, 16> zeros{};
    for (size_t offset = 0; offset < FlashSector::kSize; offset += sizeof zeros) {
      if (!copy.sector->write(offset, zeros.data(), sizeof zeros)) break;
    }
    copy.used = kRecords;
    if (!copy.sector->erase()) return false;
    copy.used = 0;
    return true;
  }

  std::array<Copy, 2> copies_;
};

}  // namespace e2m
