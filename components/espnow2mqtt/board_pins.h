#pragma once

#ifdef USE_ESP32

#include <cstdint>

namespace esphome::espnow2mqtt {

/// A sentence for the user, or nullptr if the bridge can use the pin as an output. It can't know what else the board has.
const char *why_not(int32_t pin);

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
