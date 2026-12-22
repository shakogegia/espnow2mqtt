#pragma once

#include <utility>

#include "espnow2mqtt/device_driver.h"

namespace e2m {

// The radio, flash and RTC memory of the chip. It uses ESP-IDF only, which
// Arduino has inside. The radio is its own: nothing else may use Wi-Fi.
DevicePort& esp32_port();

// A device on an ESP32 of any kind with Wi-Fi. There can be one per chip. The
// task that calls it needs 8 KB of stack, which Arduino's loop() has.
class Esp32Device : public DeviceDriver {
 public:
  explicit Esp32Device(DeviceOptions options) : DeviceDriver(esp32_port(), std::move(options)) {}
};

}  // namespace e2m
