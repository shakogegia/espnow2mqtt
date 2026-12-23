#include "check.h"
#include "espnow2mqtt/wake_pins.h"

using namespace e2m;

namespace {

int count(uint64_t pins) { return __builtin_popcountll(pins); }

// Every way for 5 pins to be unused, wait for high or wait for low.
template <class Check>
void for_all_levels(Check check) {
  for (int code = 0; code < 3 * 3 * 3 * 3 * 3; ++code) {
    PinLevels waiting;
    int rest = code;
    for (uint8_t i = 0; i < 5; ++i, rest /= 3) {
      if (rest % 3) waiting.add(static_cast<uint8_t>(i * 9), rest % 3 == 1);
    }
    check(waiting);
  }
}

}  // namespace

TEST(pin_levels_know_every_gpio) {
  PinLevels pins;
  pins.add(0, false);
  pins.add(39, true);
  CHECK(pins.has(0, false) && !pins.has(0, true));
  CHECK(pins.has(39, true) && !pins.has(39, false));
  CHECK(!pins.has(64, true) && !pins.has(255, false));
}

TEST(one_wake_pin_needs_only_ext0) {
  for (const bool any_low : {false, true}) {
    for (const bool level : {false, true}) {
      PinLevels waiting;
      waiting.add(33, level);
      const ExtWakePlan plan = plan_ext_wake(waiting, any_low);
      CHECK_EQ(plan.ext0.value_or(0), 33);
      CHECK_EQ(plan.ext0_level, level);
      CHECK_EQ(plan.ext1, uint64_t{0});
      CHECK_EQ(plan.left_out, uint64_t{0});
    }
  }
  CHECK(!plan_ext_wake({}, true).ext0.has_value());
}

TEST(every_wake_pin_waits_for_its_own_level_or_is_left_out) {
  for (const bool any_low : {false, true}) {
    for_all_levels([&](const PinLevels& waiting) {
      const ExtWakePlan plan = plan_ext_wake(waiting, any_low);
      const uint64_t ext0 = plan.ext0 ? uint64_t{1} << *plan.ext0 : 0;
      CHECK_EQ(ext0 | plan.ext1 | plan.left_out, waiting.high | waiting.low);
      CHECK_EQ(count(ext0) + count(plan.ext1) + count(plan.left_out),
               count(waiting.high | waiting.low));
      if (plan.ext0) CHECK(waiting.has(*plan.ext0, plan.ext0_level));
      CHECK_EQ(plan.ext1 & ~(plan.ext1_level ? waiting.high : waiting.low), uint64_t{0});
      if (!any_low && !plan.ext1_level) CHECK(count(plan.ext1) <= 1);
    });
  }
}

TEST(a_wake_pin_is_only_left_out_if_the_chip_has_no_room) {
  for_all_levels([](const PinLevels& waiting) {
    const int high = count(waiting.high);
    const int low = count(waiting.low);
    // ESP32-S2 and S3: one pin may differ from the others.
    const int differ = high < low ? high : low;
    CHECK_EQ(count(plan_ext_wake(waiting, true).left_out), differ > 1 ? differ - 1 : 0);
    // ESP32: any number may wait for high, but only one for low beside them.
    const int lows = high == 0 ? 2 : 1;
    CHECK_EQ(count(plan_ext_wake(waiting, false).left_out), low > lows ? low - lows : 0);
  });
}
