#pragma once

#include <cstddef>
#include <cstdint>

#include "espnow2mqtt/toolchain.h"

namespace e2m {

// Random bytes that are good enough for a private key. False if there are none.
// crypto.cpp has it for PSA, and esp8266_device.cpp for the ESP8266.
bool fill_random(uint8_t* out, size_t size);

}  // namespace e2m
