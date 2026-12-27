#include <algorithm>
#include <random>
#include <vector>

#include "check.h"
#include "espnow2mqtt/device.h"
#include "espnow2mqtt/flash_log.h"

using namespace e2m;

namespace {

using Log = FlashLog<DeviceFlash>;

// What a power loss leaves of a sector that was being erased
enum class Torn { Nothing, Front, Back, Random };

// Fails after some more steps. A step is one written word or one erase.
struct Power {
  size_t steps_left = SIZE_MAX;
  Torn torn = Torn::Nothing;
  bool failed_in_erase = false;
  size_t zeros_left = 0;  // if it failed in the zeros before an erase: how many were to come
  std::mt19937 random{1};

  bool step() {
    if (steps_left == 0) return false;
    --steps_left;
    return true;
  }
};

struct Sector final : FlashSector {
  std::vector<uint32_t> words = std::vector<uint32_t>(kSize / 4, 0x12345678);  // another project's
  Power own_power;
  Power& power;
  int erases = 0;
  int reads = 0;
  bool readable = true;

  Sector() : power(own_power) {}
  explicit Sector(Power& shared) : power(shared) {}

  bool read(size_t offset, uint32_t* data, size_t size) override {
    CHECK(offset % 4 == 0 && size % 4 == 0 && offset + size <= kSize);
    std::copy_n(words.begin() + offset / 4, size / 4, data);
    ++reads;
    return readable;
  }
  // Flash can only turn bits off. A word that the power fails in has some of them off.
  bool write(size_t offset, const uint32_t* data, size_t size) override {
    CHECK(offset % 4 == 0 && size % 4 == 0 && offset + size <= kSize);
    for (size_t i = 0; i < size / 4; ++i) {
      uint32_t& word = words[offset / 4 + i];
      if (!power.step()) {
        if (!failed) {
          word &= data[i] | power.random();
          power.zeros_left = data[i] == 0 ? kSize / 4 - (offset / 4 + i) : 0;
        }
        failed = true;
        return false;
      }
      CHECK(data[i] == 0 || word == UINT32_MAX);  // a value only goes where nothing is
      word &= data[i];
    }
    return true;
  }
  // An erase turns them on, and not all at once.
  bool erase() override {
    ++erases;
    if (power.step()) {
      std::fill(words.begin(), words.end(), UINT32_MAX);
      return true;
    }
    if (failed) return false;
    failed = true;
    power.failed_in_erase = true;
    const auto half = words.begin() + words.size() / 2;
    if (power.torn == Torn::Front) std::fill(words.begin(), half, UINT32_MAX);
    if (power.torn == Torn::Back) std::fill(half, words.end(), UINT32_MAX);
    if (power.torn == Torn::Random) {
      for (uint32_t& word : words) word |= power.random();
    }
    return false;
  }
  void power_is_back() { failed = false; }

 private:
  bool failed = false;  // since the power went
};

DeviceFlash with_epoch(uint32_t epoch) {
  DeviceFlash flash;
  flash.epoch = epoch;
  flash.key.bytes.fill(static_cast<uint8_t>(epoch));
  return flash;
}

uint32_t epoch_in(Log log) {
  const std::optional<DeviceFlash> flash = log.load();
  return flash ? flash->epoch : UINT32_MAX;
}

// The step to try after one that the power failed in. The zeros before an erase are a
// thousand steps that are much the same, so most of them are left out.
size_t step_after(size_t step, const Power& power) {
  return step + std::clamp<size_t>(power.zeros_left, 1, 13);
}

// A device with two sectors that saves a higher epoch each time, and starts again when a save
// fails. What it reads then is never older than what it had, or than a save that worked.
struct Chip {
  Power power;
  Sector first{power};
  Sector second{power};
  uint32_t saved = 0;   // the last save that worked
  uint32_t loaded = 0;  // what the last start found
  uint32_t tried = 0;

  void start() {
    power.steps_left = SIZE_MAX;
    first.power_is_back();
    second.power_is_back();
    const uint32_t found = epoch_in(Log(first, &second));
    CHECK(found >= saved && found >= loaded && found <= tried);
    loaded = found;
  }

  // Returns whether the power held.
  bool save_some(int times) {
    Log log(first, &second);
    CHECK(log.load().has_value());
    for (int i = 0; i < times; ++i) {
      if (!log.save(with_epoch(++tried))) return false;
      saved = tried;
    }
    return true;
  }
};

}  // namespace

TEST(flash_log_starts_empty_on_a_blank_sector_and_on_foreign_data) {
  Sector sector;
  Log log(sector);
  CHECK_EQ(epoch_in(log), 0u);
  CHECK(log.load() && !log.has_value());
  sector.erase();
  CHECK_EQ(epoch_in(Log(sector)), 0u);

  Sector second;
  Log both(sector, &second);
  CHECK_EQ(epoch_in(both), 0u);
  CHECK(both.load() && !both.has_value());
  CHECK(both.save(DeviceFlash{}));
  CHECK(both.has_value());
  CHECK(both.load() && both.has_value());
}

TEST(flash_log_keeps_the_newest_value_and_erases_rarely) {
  Sector sector;
  for (uint32_t epoch = 1; epoch <= 500; ++epoch) {
    Log log(sector);  // as after a restart
    CHECK_EQ(epoch_in(log), epoch - 1);
    CHECK(log.save(with_epoch(epoch)));
    CHECK_EQ(epoch_in(log), epoch);
    const DeviceFlash loaded = *log.load();
    CHECK_EQ(loaded.key.bytes[15], static_cast<uint8_t>(epoch));
  }
  const int records = static_cast<int>(Log::kRecords);
  CHECK_EQ(sector.erases, 1 + 499 / records);
}

TEST(flash_log_keeps_the_old_value_if_the_power_fails_during_a_write) {
  constexpr size_t kWords = Log::kRecordSize / 4;
  for (size_t words = 0; words < kWords; ++words) {
    Sector sector;
    CHECK(Log(sector).save(with_epoch(1)));
    sector.power.steps_left = words;
    CHECK(!Log(sector).save(with_epoch(2)));
    sector.power.steps_left = SIZE_MAX;
    sector.power_is_back();

    Log log(sector);
    CHECK_EQ(epoch_in(log), 1u);
    CHECK(log.save(with_epoch(2)));
    CHECK_EQ(epoch_in(Log(sector)), 2u);
  }
}

TEST(flash_log_says_when_the_flash_can_not_be_read) {
  Sector sector;
  sector.readable = false;
  Log log(sector);
  CHECK(!log.load());
  CHECK(!log.save(with_epoch(1)));

  Sector first;
  Log both(first, &sector);
  CHECK(!both.load());
  CHECK(!both.save(with_epoch(1)));
  sector.readable = true;
  CHECK(both.save(with_epoch(1)));
  CHECK_EQ(epoch_in(both), 1u);
}

TEST(flash_log_with_two_sectors_keeps_the_newest_value_in_both) {
  Sector first;
  Sector second;
  for (uint32_t epoch = 1; epoch <= 500; ++epoch) {
    Log log(first, &second);
    CHECK_EQ(epoch_in(log), epoch - 1);
    CHECK(log.save(with_epoch(epoch)));
    CHECK_EQ(epoch_in(Log(first)), epoch);
    CHECK_EQ(epoch_in(Log(second)), epoch);
  }
  const int records = static_cast<int>(Log::kRecords);
  CHECK_EQ(first.erases, 1 + 499 / records);
  CHECK_EQ(second.erases, 1 + 499 / records);
}

// A device on a battery reads its flash at every wake, and seldom saves.
TEST(flash_log_with_two_sectors_reads_the_second_one_only_if_it_has_to) {
  Sector first;
  Sector second;
  CHECK(Log(first, &second).save(with_epoch(1)));
  second.reads = 0;

  Log log(first, &second);
  CHECK(log.load()->epoch == 1);
  CHECK(log.has_value());
  CHECK_EQ(second.reads, 0);
  CHECK(log.save(with_epoch(2)));
  CHECK(second.reads > 0);
  CHECK_EQ(epoch_in(Log(second)), 2u);
}

// Everything that a power loss can do to a device that saves about 100 times, which erases
// each sector twice: once for what another project left there, and once when it is full.
TEST(flash_log_with_two_sectors_keeps_a_value_wherever_the_power_fails) {
  const int saves = static_cast<int>(Log::kRecords) + 10;
  size_t steps = 0;
  {
    Chip chip;
    chip.start();
    CHECK(chip.save_some(saves));
    steps = SIZE_MAX - chip.power.steps_left;
    CHECK(steps > 4 * FlashSector::kSize / 4);  // 4 times the zeros of an erase
  }
  int erases_cut = 0;
  for (size_t step = 0; step < steps;) {
    size_t next = step + 1;
    for (const Torn torn : {Torn::Nothing, Torn::Front, Torn::Back, Torn::Random}) {
      Chip chip;
      chip.start();
      chip.power.torn = torn;
      chip.power.random.seed(static_cast<uint32_t>(step));
      chip.power.steps_left = step;
      CHECK(!chip.save_some(saves));
      chip.start();
      // What it found is what it finds again, and it can go on from there
      const uint32_t found = chip.loaded;
      chip.start();
      CHECK_EQ(chip.loaded, found);
      CHECK(chip.save_some(3));
      chip.start();
      CHECK_EQ(chip.loaded, chip.saved);
      next = step_after(step, chip.power);
      if (!chip.power.failed_in_erase) break;  // the rest is the same
      ++erases_cut;
    }
    step = next;
  }
  CHECK(erases_cut >= 4 * 4);
}

// The power fails again and again, also while the device recovers from the last time.
TEST(flash_log_with_two_sectors_keeps_a_value_if_the_power_fails_often) {
  std::mt19937 random(7);
  for (int run = 0; run < 100; ++run) {
    Chip chip;
    chip.start();
    for (int cut = 0; cut < 60; ++cut) {
      chip.power.torn = static_cast<Torn>(random() % 4);
      // Often soon after the start, where a sector that was being erased is erased again
      chip.power.steps_left = random() % (random() % 2 == 0 ? 40 : 3000);
      chip.save_some(1 + static_cast<int>(random() % 150));
      chip.start();
    }
    CHECK(chip.save_some(1));
    chip.start();
    CHECK_EQ(chip.loaded, chip.saved);
    CHECK(chip.saved >= 60u);
  }
}

// Something else overwrites a sector, or the flash loses it. Then the power fails too, at
// every step of the next save.
TEST(flash_log_with_two_sectors_survives_the_loss_of_either_one) {
  const uint32_t full = static_cast<uint32_t>(Log::kRecords);
  for (const uint32_t saves : {2u, full}) {
    Chip chip;
    chip.start();
    CHECK(chip.save_some(static_cast<int>(saves)));
    const std::vector<uint32_t> first = chip.first.words;
    const std::vector<uint32_t> second = chip.second.words;
    for (const bool loses_first : {true, false}) {
      for (const uint32_t left_over : {UINT32_MAX, 0u, 0x12345678u}) {
        size_t step = 0;
        for (bool held = false; !held;) {
          chip.power.zeros_left = 0;
          for (const Torn torn : {Torn::Nothing, Torn::Front, Torn::Back, Torn::Random}) {
            chip.first.words = first;
            chip.second.words = second;
            Sector& lost = loses_first ? chip.first : chip.second;
            std::fill(lost.words.begin(), lost.words.end(), left_over);
            chip.saved = chip.loaded = chip.tried = saves;
            chip.start();
            chip.power.torn = torn;
            chip.power.failed_in_erase = false;
            chip.power.steps_left = step;
            held = chip.save_some(1);
            chip.start();
            CHECK(chip.save_some(1));
            CHECK_EQ(epoch_in(Log(chip.first)), chip.saved);
            CHECK_EQ(epoch_in(Log(chip.second)), chip.saved);
            if (!chip.power.failed_in_erase) break;
          }
          step = step_after(step, chip.power);
        }
        CHECK(step > Log::kRecordSize / 4);
      }
    }
  }
}

TEST(flash_log_erases_a_sector_that_takes_no_zeros) {
  struct NoZeros final : FlashSector {
    Sector flash;
    bool read(size_t offset, uint32_t* data, size_t size) override {
      return flash.read(offset, data, size);
    }
    bool write(size_t offset, const uint32_t* data, size_t size) override {
      return data[0] != 0 && flash.write(offset, data, size);
    }
    bool erase() override { return flash.erase(); }
  };
  NoZeros first;
  NoZeros second;
  const uint32_t saves = 2 * static_cast<uint32_t>(Log::kRecords);
  for (uint32_t epoch = 1; epoch <= saves; ++epoch) {
    CHECK(Log(first, &second).save(with_epoch(epoch)));
  }
  CHECK_EQ(epoch_in(Log(first, &second)), saves);
  CHECK_EQ(first.flash.erases, 2);
  CHECK_EQ(second.flash.erases, 2);
}

// What a power loss left of an erase can look free where it isn't.
TEST(flash_log_erases_a_sector_again_that_was_not_erased_to_the_end) {
  Chip chip;
  chip.start();
  chip.power.torn = Torn::Back;
  chip.power.steps_left = FlashSector::kSize / 4;  // the zeros, and then the erase fails
  CHECK(!chip.save_some(1));
  CHECK(chip.power.failed_in_erase);
  CHECK_EQ(chip.first.erases, 1);
  CHECK_EQ(chip.first.words.front(), 0u);
  CHECK_EQ(chip.first.words.back(), UINT32_MAX);

  chip.start();
  CHECK(chip.save_some(1));
  CHECK_EQ(chip.first.erases, 2);
  // and the value is in the first place
  CHECK_EQ(chip.first.words[Log::kRecordSize / 4], UINT32_MAX);
}

// An update of an older version leaves the end of the new firmware in the second sector.
TEST(flash_log_with_two_sectors_takes_over_from_a_version_with_one) {
  Sector first;
  Sector second;
  for (uint32_t epoch = 1; epoch <= 40; ++epoch) CHECK(Log(first).save(with_epoch(epoch)));
  std::fill(second.words.begin(), second.words.begin() + 100, 0xE2D1002C);
  std::fill(second.words.begin() + 100, second.words.end(), UINT32_MAX);

  Log log(first, &second);
  CHECK_EQ(epoch_in(log), 40u);
  CHECK(log.save(with_epoch(41)));
  CHECK_EQ(epoch_in(Log(first)), 41u);
  CHECK_EQ(epoch_in(Log(second)), 41u);
  CHECK_EQ(first.erases, 1);
}

// An older version reads and writes only the first sector. What the second one has is old then.
TEST(flash_log_with_two_sectors_follows_an_older_version_that_ran_in_between) {
  Sector first;
  Sector second;
  for (uint32_t epoch = 1; epoch <= 5; ++epoch) {
    CHECK(Log(first, &second).save(with_epoch(epoch)));
  }
  CHECK_EQ(epoch_in(Log(first)), 5u);
  const uint32_t full = static_cast<uint32_t>(Log::kRecords);
  for (uint32_t epoch = 6; epoch <= full; ++epoch) CHECK(Log(first).save(with_epoch(epoch)));
  CHECK_EQ(epoch_in(Log(second)), 5u);

  // The first sector is full now. It keeps the value until the second one has the next.
  Log log(first, &second);
  CHECK_EQ(epoch_in(log), full);
  second.power.steps_left = 3;
  CHECK(!log.save(with_epoch(full + 1)));
  second.power.steps_left = SIZE_MAX;
  second.power_is_back();
  CHECK_EQ(epoch_in(Log(first, &second)), full);
  CHECK(Log(first, &second).save(with_epoch(full + 1)));
  CHECK_EQ(epoch_in(Log(first)), full + 1);
  CHECK_EQ(epoch_in(Log(second)), full + 1);
}
