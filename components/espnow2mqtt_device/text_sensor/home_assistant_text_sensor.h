#pragma once

#include "../espnow2mqtt_device.h"
#include "esphome/components/text_sensor/text_sensor.h"

namespace esphome::espnow2mqtt_device {

/// A state of Home Assistant as it is, such as "sunny"
class HomeAssistantTextSensor final : public text_sensor::TextSensor, public StateListener {
 public:
  void on_state(const std::optional<std::string> &state) override { this->publish_state(state.value_or("unknown")); }
};

}  // namespace esphome::espnow2mqtt_device
