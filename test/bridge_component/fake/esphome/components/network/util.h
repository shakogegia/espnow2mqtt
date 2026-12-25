#pragma once
#include "platform.h"

namespace esphome::network {
inline bool is_connected() { return chip.wifi_up; }
}  // namespace esphome::network
