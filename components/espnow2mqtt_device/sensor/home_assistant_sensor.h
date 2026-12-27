#pragma once

#include "../espnow2mqtt_device.h"
#include "esphome/components/sensor/sensor.h"

namespace esphome::espnow2mqtt_device {

/// A number that Home Assistant has, such as the temperature outside
class HomeAssistantSensor final : public sensor::Sensor, public StateListener {
 public:
  void on_state(const std::optional<std::string> &state) override {
    // "unknown" and "unavailable" are no numbers either
    this->publish_state(state.has_value() ? parse_number<float>(*state).value_or(NAN) : NAN);
  }
};

}  // namespace esphome::espnow2mqtt_device
