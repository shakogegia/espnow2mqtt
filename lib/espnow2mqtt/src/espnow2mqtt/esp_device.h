#pragma once

// For a sketch that runs on both chips.
#ifdef ESP8266
#include "espnow2mqtt/esp8266_device.h"
#else
#include "espnow2mqtt/esp32_device.h"
#endif

namespace e2m {

#ifdef ESP8266
using EspDevice = Esp8266Device;
#else
using EspDevice = Esp32Device;
#endif

}  // namespace e2m
