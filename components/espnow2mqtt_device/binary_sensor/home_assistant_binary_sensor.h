#pragma once

#include "../espnow2mqtt_device.h"
#include "esphome/components/binary_sensor/binary_sensor.h"

namespace esphome::espnow2mqtt_device {

/// Something in Home Assistant that is on or off, or an attribute that is true or false
class HomeAssistantBinarySensor final : public binary_sensor::BinarySensor, public StateListener {
 public:
  void on_state(const std::optional<std::string> &state) override {
    if (state == "on" || state == "true") {
      this->publish_state(true);
    } else if (state == "off" || state == "false") {
      this->publish_state(false);
    } else {
      this->invalidate_state();
    }
  }
};

}  // namespace esphome::espnow2mqtt_device
