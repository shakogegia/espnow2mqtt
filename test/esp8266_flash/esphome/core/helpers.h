// Instead of ESPHome's own, which needs the whole core of the chip.
#pragma once
#include <type_traits>

namespace esphome {
using std::enable_if_t;
using std::is_trivially_copyable;
struct InterruptLock {};
struct SoftWdtPause {};
}  // namespace esphome
