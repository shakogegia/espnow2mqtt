#pragma once

#include <cstddef>
#include <cstdint>

#include "espnow2mqtt/toolchain.h"

namespace e2m {

// Random bytes that are good enough for a private key. False if there are none.
// Only crypto_bearssl.cpp needs it, because PSA brings its own.
// esp8266_device.cpp has the one for the chip.
bool fill_random(uint8_t* out, size_t size);

}  // namespace e2m
