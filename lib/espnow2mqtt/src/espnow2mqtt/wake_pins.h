#pragma once

#include <cstdint>
#include <optional>

#include "espnow2mqtt/toolchain.h"

namespace e2m {

// GPIOs by the level that wakes the chip, or that woke it. Bit 4 is GPIO 4.
struct PinLevels {
  uint64_t high = 0;
  uint64_t low = 0;

  bool has(uint8_t gpio, bool level) const {
    return gpio < 64 && ((level ? high : low) >> gpio & 1);
  }
  void add(uint8_t gpio, bool level) { (level ? high : low) |= uint64_t{1} << gpio; }
};

// The ESP32, S2 and S3 have two circuits for this. EXT0 takes one pin with any
// level. EXT1 takes many pins, all with the same level. On the first ESP32, EXT1
// waits until all of its pins are low, so there it can only take one low pin.
struct ExtWakePlan {
  std::optional<uint8_t> ext0;
  bool ext0_level = false;
  uint64_t ext1 = 0;
  bool ext1_level = false;
  uint64_t left_out = 0;  // can't wake the chip as long as the others have their levels
};

inline ExtWakePlan plan_ext_wake(PinLevels waiting, bool ext1_wakes_on_any_low) {
  const auto count = [](uint64_t pins) { return __builtin_popcountll(pins); };
  const auto lowest = [](uint64_t pins) { return pins & (~pins + 1); };

  ExtWakePlan plan;
  if (ext1_wakes_on_any_low) {
    plan.ext1_level = count(waiting.high) >= count(waiting.low);
  } else {
    plan.ext1_level = waiting.high != 0;
  }
  uint64_t many = plan.ext1_level ? waiting.high : waiting.low;
  uint64_t few = plan.ext1_level ? waiting.low : waiting.high;
  // EXT0 can take one of the many if the others don't need it.
  const uint64_t single = lowest(few ? few : many);
  if (single) {
    plan.ext0 = static_cast<uint8_t>(__builtin_ctzll(single));
    plan.ext0_level = (waiting.high & single) != 0;
  }
  few &= ~single;
  many &= ~single;
  plan.ext1 = plan.ext1_level || ext1_wakes_on_any_low ? many : lowest(many);
  plan.left_out = few | (many & ~plan.ext1);
  return plan;
}

}  // namespace e2m
