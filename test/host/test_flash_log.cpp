#include <algorithm>
#include <vector>

#include "check.h"
#include "espnow2mqtt/device.h"
#include "espnow2mqtt/flash_log.h"

using namespace e2m;

namespace {

// Loses power after some more words, or in the middle of an erase.
struct Sector final : FlashSector {
  std::vector<uint32_t> words = std::vector<uint32_t>(kSize / 4, 0x12345678);  // another project's
  size_t words_left = SIZE_MAX;
  int erases = 0;
  bool readable = true;

  bool read(size_t offset, uint32_t* data, size_t size) override {
    CHECK(offset % 4 == 0 && size % 4 == 0 && offset + size <= kSize);
    std::copy_n(words.begin() + offset / 4, size / 4, data);
    return readable;
  }
  bool write(size_t offset, const uint32_t* data, size_t size) override {
    CHECK(offset % 4 == 0 && size % 4 == 0 && offset + size <= kSize);
    for (size_t i = 0; i < size / 4; ++i) {
      if (words_left == 0) return false;
      --words_left;
      CHECK_EQ(words[offset / 4 + i], UINT32_MAX);  // erased, and never written since
      words[offset / 4 + i] = data[i];
    }
    return true;
  }
  bool erase() override {
    ++erases;
    if (words_left == 0) return false;
    std::fill(words.begin(), words.end(), UINT32_MAX);
    return true;
  }
};

DeviceFlash with_epoch(uint32_t epoch) {
  DeviceFlash flash;
  flash.epoch = epoch;
  flash.key.bytes.fill(static_cast<uint8_t>(epoch));
  return flash;
}

uint32_t epoch_in(FlashLog<DeviceFlash> log) {
  const std::optional<DeviceFlash> flash = log.load();
  return flash ? flash->epoch : UINT32_MAX;
}

}  // namespace

TEST(flash_log_starts_empty_on_a_blank_sector_and_on_foreign_data) {
  Sector sector;
  CHECK_EQ(epoch_in(FlashLog<DeviceFlash>(sector)), 0u);
  sector.erase();
  CHECK_EQ(epoch_in(FlashLog<DeviceFlash>(sector)), 0u);
}

TEST(flash_log_keeps_the_newest_value_and_erases_rarely) {
  Sector sector;
  for (uint32_t epoch = 1; epoch <= 500; ++epoch) {
    FlashLog<DeviceFlash> log(sector);  // as after a restart
    CHECK_EQ(epoch_in(log), epoch - 1);
    CHECK(log.save(with_epoch(epoch)));
    CHECK_EQ(epoch_in(log), epoch);
    const DeviceFlash loaded = *log.load();
    CHECK_EQ(loaded.key.bytes[15], static_cast<uint8_t>(epoch));
  }
  const int records = static_cast<int>(FlashLog<DeviceFlash>::kRecords);
  CHECK_EQ(sector.erases, 1 + 499 / records);
}

TEST(flash_log_keeps_the_old_value_if_the_power_fails_during_a_write) {
  constexpr size_t kWords = FlashLog<DeviceFlash>::kRecordSize / 4;
  for (size_t words = 0; words < kWords; ++words) {
    Sector sector;
    CHECK(FlashLog<DeviceFlash>(sector).save(with_epoch(1)));
    sector.words_left = words;
    CHECK(!FlashLog<DeviceFlash>(sector).save(with_epoch(2)));
    sector.words_left = SIZE_MAX;

    FlashLog<DeviceFlash> log(sector);
    CHECK_EQ(epoch_in(log), 1u);
    CHECK(log.save(with_epoch(2)));
    CHECK_EQ(epoch_in(FlashLog<DeviceFlash>(sector)), 2u);
  }
}

TEST(flash_log_says_when_the_flash_can_not_be_read) {
  Sector sector;
  sector.readable = false;
  FlashLog<DeviceFlash> log(sector);
  CHECK(!log.load());
  CHECK(!log.save(with_epoch(1)));
}
