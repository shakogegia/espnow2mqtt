// A device on an ESP8266 keeps its bridge: from the last release that had the pairing in one
// place to this version, through an update over ESP-NOW, and through a power loss in any
// write or erase. The code is the real one of both versions, and of ESPHome's preferences.

#include <cstddef>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "check.h"
#include "chip.h"
#include "firmware.h"

using namespace chip;

namespace {

using Start = std::unique_ptr<Firmware> (*)(Framework);
using Image = std::vector<uint8_t>;

// What a firmware tells the test from its process
enum Note : size_t { kLoaded, kBridge, kEpoch, kTried, kSaved, kUpdated, kOtherSaved };

struct Setup {
  const char* name;
  Framework framework;
  Layout layout;
  bool has_room_for_update;  // for a second firmware in front of the file system
};
const Setup kSketch4m = {"sketch, 4 MB", Framework::Arduino, kArduino4m, true};
const Setup kSketch1m = {"sketch, 1 MB", Framework::Arduino, kArduino1m, false};
const Setup kSketch1m64 = {"sketch, 1 MB with a small file system", Framework::Arduino, kArduino1m64, true};
const Setup kEsphome4mSetup = {"ESPHome, 4 MB", Framework::Esphome, kEsphome4m, true};
const Setup kEsphome1mSetup = {"ESPHome, 1 MB", Framework::Esphome, kEsphome1m, true};
const Setup kSetups[] = {kSketch4m, kSketch1m, kSketch1m64, kEsphome4mSetup, kEsphome1mSetup};

// A firmware that the update's own check takes: as crc8266() and add_crc() in the core's
// elf2bin.py.
Image make_image(size_t size) {
  Image image(size);
  for (size_t i = 0; i < size; ++i) image[i] = static_cast<uint8_t>(i * 7 + i / 251 + size);
  image[0] = image[4096] = 0xe9;
  image[2] = 0;
  image[3] = 0x40;
  const auto put_word = [&](size_t at, uint32_t word) {
    for (int i = 0; i < 4; ++i) image[at + i] = static_cast<uint8_t>(word >> 8 * i);
  };
  put_word(4112, 0);
  put_word(4116, 0);
  uint32_t crc = 0xffffffff;
  for (const uint8_t byte : image) {
    for (int bit = 7; bit >= 0; --bit) {
      const bool high = crc >> 31 != (byte >> bit & 1u);
      crc = crc << 1 ^ (high ? 0x04c11db7 : 0);
    }
  }
  put_word(4112, static_cast<uint32_t>(size));
  put_word(4116, crc);
  return image;
}

// About as large as a real one, and not a whole number of sectors
const Image& old_image() {
  static const Image image = make_image(400'336);
  return image;
}
const Image& new_image() {
  static const Image image = make_image(409'584);
  return image;
}

uint32_t& note(Note which) { return the().notes[which]; }

void clear_notes() { std::memset(the().notes, 0, sizeof the().notes); }

// The firmware's part of a start: it loads, as every device does first.
std::unique_ptr<Firmware> loaded(Start start, const Setup& setup) {
  std::unique_ptr<Firmware> firmware = start(setup.framework);
  if (const std::optional<Saved> saved = firmware->load()) {
    note(kBridge) = saved->bridge;
    note(kEpoch) = saved->epoch;
    note(kLoaded) = 1;
  }
  return firmware;
}

bool save(Firmware& firmware, const Saved& saved) {
  note(kTried) = saved.epoch;
  if (!firmware.save(saved)) return false;
  note(kSaved) = saved.epoch;
  return true;
}

// One start in which the device only loads. Without a value, it couldn't read its flash.
std::optional<Saved> start_and_load(Start start, const Setup& setup) {
  clear_notes();
  CHECK(power_on([&] { loaded(start, setup); }));
  if (note(kLoaded) == 0) return std::nullopt;
  return Saved{static_cast<uint8_t>(note(kBridge)), note(kEpoch)};
}

bool has(const std::optional<Saved>& saved, uint8_t bridge, uint32_t epoch) {
  return saved && saved->bridge == bridge && saved->epoch == epoch;
}

// A new chip with the released firmware, paired with bridge 5 a few starts ago.
void make_released(const Setup& setup) {
  make(setup.layout);
  install_over_usb(old_image().data(), static_cast<uint32_t>(old_image().size()), setup.layout);
  CHECK(has(start_and_load(start_released, setup), 0, 0));
  clear_notes();
  CHECK(power_on([&] {
    const auto firmware = loaded(start_released, setup);
    save(*firmware, {5, 1});
    if (setup.framework == Framework::Esphome) firmware->save_other(1);
    save(*firmware, {5, 2});
  }));
  CHECK_EQ(note(kSaved), 2u);
}

// The released firmware gets this version over ESP-NOW, and the bootloader installs it.
void update_to_this_version(const Setup& setup) {
  clear_notes();
  CHECK(power_on([&] {
    const auto firmware = loaded(start_released, setup);
    note(kUpdated) = firmware->update(new_image());
  }));
  CHECK_EQ(note(kUpdated), 1u);
  CHECK(boot());
  CHECK(std::memcmp(the().flash, new_image().data(), new_image().size()) == 0);
}

// Or it gets it over USB, which leaves the rest of the flash as it is.
void install_this_version_over_usb(const Setup& setup) {
  install_over_usb(new_image().data(), static_cast<uint32_t>(new_image().size()), setup.layout);
}

void make_updated(const Setup& setup, bool over_usb = false) {
  make_released(setup);
  if (over_usb || !setup.has_room_for_update) {
    install_this_version_over_usb(setup);
  } else {
    update_to_this_version(setup);
  }
}

struct Snapshot {
  Snapshot() : chip(new Chip(the())) {}
  // The flash behind its size is never written
  void restore() const { std::memcpy(&the(), chip.get(), offsetof(Chip, flash) + chip->layout.flash_size); }
  std::unique_ptr<Chip> chip;
};

// What a device does in a start after it has loaded, with a power loss at `lost_at`: it
// saves `saves` times from `epoch` on, and ESPHome's other components save in between.
// Returns whether the power held.
bool run(Start start, const Setup& setup, uint32_t epoch, int saves, int64_t lost_at) {
  clear_notes();
  return power_on(
      [&] {
        const auto firmware = loaded(start, setup);
        if (note(kLoaded) == 0) return;
        const uint8_t bridge = static_cast<uint8_t>(note(kBridge));
        for (int i = 0; i < saves; ++i) {
          if (!save(*firmware, {bridge, epoch + i})) return;
          if (setup.framework == Framework::Esphome && i % 3 == 0) {
            if (firmware->save_other(epoch + i)) note(kOtherSaved) = 1;
          }
        }
      },
      lost_at);
}

// After a power loss in run(): at the next start the device still has its bridge, with the
// last epoch that it saved or the one that it was saving. Then it goes on.
void check_after_power_loss(const Setup& setup, uint32_t epoch_before, int64_t lost_at) {
  const uint32_t saved = note(kSaved) != 0 ? note(kSaved) : epoch_before;
  const uint32_t tried = note(kTried) != 0 ? note(kTried) : epoch_before;
  const bool held = run(start_this, setup, tried + 1, 2, -1);
  const bool kept = held && note(kLoaded) != 0 && note(kBridge) == 5 && note(kEpoch) >= saved &&
                    note(kEpoch) <= tried;
  if (!kept) {
    check::fail(__FILE__, __LINE__,
                std::string(setup.name) + ": power lost at step " + std::to_string(lost_at) + ", found " +
                    (note(kLoaded) != 0 ? "bridge " + std::to_string(note(kBridge)) + " epoch " +
                                              std::to_string(note(kEpoch))
                                        : std::string("an unreadable flash")) +
                    ", saved epoch " + std::to_string(saved) + ", tried " + std::to_string(tried));
    return;
  }
  CHECK_EQ(note(kSaved), tried + 2);
  CHECK(has(start_and_load(start_this, setup), 5, tried + 2));
}

// The steps that run() takes without a power loss
uint64_t steps_of(Start start, const Setup& setup, uint32_t epoch, int saves) {
  const Snapshot before;
  CHECK(run(start, setup, epoch, saves, -1));
  CHECK_EQ(note(kSaved), epoch + saves - 1);
  const uint64_t steps = the().steps;
  before.restore();
  return steps;
}

}  // namespace

TEST(a_device_keeps_its_bridge_from_the_release_to_this_version) {
  for (const Setup& setup : kSetups) {
    for (const bool over_usb : {false, true}) {
      if (!over_usb && !setup.has_room_for_update) continue;
      make_released(setup);
      CHECK(has(start_and_load(start_released, setup), 5, 2));
      if (over_usb) {
        install_this_version_over_usb(setup);
      } else {
        update_to_this_version(setup);
      }
      CHECK(has(start_and_load(start_this, setup), 5, 2));
      // And it goes on from there, also when the flash has taken many saves
      CHECK(run(start_this, setup, 3, 250, -1));
      CHECK_EQ(note(kSaved), 252u);
      CHECK(has(start_and_load(start_this, setup), 5, 252));
    }
  }
}

TEST(a_new_device_pairs_and_keeps_its_bridge) {
  for (const Setup& setup : kSetups) {
    make(setup.layout);
    install_over_usb(new_image().data(), static_cast<uint32_t>(new_image().size()), setup.layout);
    CHECK(has(start_and_load(start_this, setup), 0, 0));
    clear_notes();
    CHECK(power_on([&] { save(*loaded(start_this, setup), {5, 1}); }));
    CHECK_EQ(note(kSaved), 1u);
    CHECK(has(start_and_load(start_this, setup), 5, 1));
    // Paired with another bridge, and forgotten
    clear_notes();
    CHECK(power_on([&] { save(*loaded(start_this, setup), {9, 2}); }));
    CHECK(has(start_and_load(start_this, setup), 9, 2));
    clear_notes();
    CHECK(power_on([&] { save(*loaded(start_this, setup), {0, 3}); }));
    CHECK(has(start_and_load(start_this, setup), 0, 3));
  }
}

TEST(a_power_loss_in_the_first_start_of_this_version_keeps_the_bridge) {
  for (const Setup& setup : kSetups) {
    for (const bool over_usb : {false, true}) {
      make_updated(setup, over_usb);
      const Snapshot updated;
      const uint64_t steps = steps_of(start_this, setup, 3, 4);
      // After an update over ESP-NOW, it clears what that left where the pairing goes
      CHECK(over_usb || !setup.has_room_for_update || steps > 60);
      for (uint64_t lost_at = 0; lost_at < steps; ++lost_at) {
        for (uint32_t random = 1; random <= 2; ++random) {
          updated.restore();
          the().random = static_cast<uint32_t>(lost_at * 2654435761u + random);
          CHECK(!run(start_this, setup, 3, 4, static_cast<int64_t>(lost_at)));
          check_after_power_loss(setup, 2, static_cast<int64_t>(lost_at));
        }
      }
    }
  }
}

TEST(a_power_loss_in_any_later_save_keeps_the_bridge) {
  for (const Setup& setup : kSetups) {
    make_updated(setup);
    CHECK(run(start_this, setup, 3, 80, -1));  // the flash is nearly full
    const Snapshot used;
    const int saves = 30;
    const uint64_t steps = steps_of(start_this, setup, 83, saves);
    for (uint64_t lost_at = 0; lost_at < steps; ++lost_at) {
      used.restore();
      the().random = static_cast<uint32_t>(lost_at * 2246822519u + 1);
      CHECK(!run(start_this, setup, 83, saves, static_cast<int64_t>(lost_at)));
      check_after_power_loss(setup, 82, static_cast<int64_t>(lost_at));
    }
  }
}

TEST(two_power_losses_in_a_row_keep_the_bridge) {
  for (const Setup& setup : kSetups) {
    make_updated(setup);
    const Snapshot updated;
    const uint64_t steps = steps_of(start_this, setup, 3, 4);
    for (uint64_t first = 0; first < steps; first += 7) {
      for (uint64_t second = first % 3; second < 140; second += 13) {
        updated.restore();
        the().random = static_cast<uint32_t>(first * 40503u + second + 1);
        CHECK(!run(start_this, setup, 3, 4, static_cast<int64_t>(first)));
        const uint32_t saved = note(kSaved) != 0 ? note(kSaved) : 2;
        const uint32_t tried = note(kTried) != 0 ? note(kTried) : 2;
        // In the next start it saves again, and the power goes again
        if (run(start_this, setup, tried + 1, 4, static_cast<int64_t>(second))) continue;
        if (note(kLoaded) != 0) CHECK(note(kBridge) == 5 && note(kEpoch) >= saved && note(kEpoch) <= tried);
        check_after_power_loss(setup, note(kLoaded) != 0 ? note(kEpoch) : saved, static_cast<int64_t>(second));
      }
    }
  }
}

// What issue 547 is about. The released version shows that the test can see it.
TEST(a_power_loss_while_esphome_saves_something_else_keeps_the_bridge) {
  const auto lost_bridges = [](Start start, const Setup& setup) {
    make_released(setup);
    if (start == start_this) {
      update_to_this_version(setup);
      CHECK(has(start_and_load(start_this, setup), 5, 2));
    }
    const Snapshot paired;
    int lost = 0;
    for (int64_t lost_at = 0; lost_at < 2; ++lost_at) {
      for (uint32_t random = 1; random <= 20; ++random) {
        paired.restore();
        the().random = random * 2654435761u;
        clear_notes();
        CHECK(!power_on([&] { loaded(start, setup)->save_other(77); }, lost_at));
        if (!has(start_and_load(start, setup), 5, 2)) ++lost;
      }
    }
    return lost;
  };
  for (const Setup& setup : {kEsphome4mSetup, kEsphome1mSetup}) {
    CHECK(lost_bridges(start_released, setup) > 0);
    CHECK_EQ(lost_bridges(start_this, setup), 0);
  }
}

TEST(an_update_of_this_version_keeps_the_bridge) {
  const Image next = make_image(412'004);
  for (const Setup& setup : kSetups) {
    make_updated(setup);
    CHECK(run(start_this, setup, 3, 3, -1));
    const Snapshot paired;
    clear_notes();
    CHECK(power_on([&] { note(kUpdated) = loaded(start_this, setup)->update(next); }));
    if (!setup.has_room_for_update) {
      CHECK_EQ(note(kUpdated), 0u);
      CHECK(!boot());
      CHECK(has(start_and_load(start_this, setup), 5, 5));
      continue;
    }
    CHECK_EQ(note(kUpdated), 1u);
    const uint64_t steps = the().steps;
    CHECK(boot());
    CHECK(std::memcmp(the().flash, next.data(), next.size()) == 0);
    CHECK(has(start_and_load(start_this, setup), 5, 5));
    // And if the power is lost while the new firmware arrives
    for (uint64_t lost_at = 0; lost_at < steps; lost_at += 37) {
      paired.restore();
      clear_notes();
      CHECK(!power_on([&] { loaded(start_this, setup)->update(next); }, static_cast<int64_t>(lost_at)));
      CHECK(!boot());
      CHECK(has(start_and_load(start_this, setup), 5, 5));
    }
  }
}

TEST(a_sketch_of_the_release_reads_what_this_version_saved) {
  for (const Setup& setup : {kSketch4m, kSketch1m, kSketch1m64}) {
    make_updated(setup);
    for (const int saves : {1, 60, 120, 250}) {
      CHECK(run(start_this, setup, 3, saves, -1));
      CHECK(has(start_and_load(start_released, setup), 5, static_cast<uint32_t>(saves) + 2));
    }
    // And this version reads what the release saved after it
    CHECK(run(start_released, setup, 300, 3, -1));
    CHECK(has(start_and_load(start_this, setup), 5, 302));
  }
}

// ESPHome's release looks in the preferences, where this version leaves nothing: an older
// firmware would go on with an epoch that was used since.
TEST(an_esphome_device_of_the_release_has_to_pair_again_after_this_version) {
  for (const Setup& setup : {kEsphome4mSetup, kEsphome1mSetup}) {
    make_updated(setup);
    CHECK(has(start_and_load(start_this, setup), 5, 2));
    CHECK(has(start_and_load(start_released, setup), 0, 0));
    // What it pairs with then counts for this version too
    clear_notes();
    CHECK(power_on([&] { save(*loaded(start_released, setup), {9, 1}); }));
    CHECK(has(start_and_load(start_this, setup), 9, 1));
    CHECK(has(start_and_load(start_this, setup), 9, 1));
  }
}

TEST(a_firmware_that_fills_the_flash_keeps_the_bridge_where_the_release_did) {
  for (const Setup& setup : {kSketch1m, kEsphome1mSetup}) {
    const uint32_t size = setup.layout.fs_start - kFlashAddress - 5000;
    const Image image = make_image(size);
    make(setup.layout);
    install_over_usb(image.data(), size, setup.layout);
    CHECK(run(start_released, setup, 1, 1, -1) == true);
    clear_notes();
    CHECK(power_on([&] { save(*loaded(start_released, setup), {5, 1}); }));
    CHECK(has(start_and_load(start_this, setup), 5, 1));
    CHECK(run(start_this, setup, 2, 120, -1));
    CHECK(has(start_and_load(start_this, setup), 5, 121));
    CHECK(has(start_and_load(start_released, setup), 5, 121));
    CHECK(std::memcmp(the().flash, image.data(), size) == 0);
  }
}
