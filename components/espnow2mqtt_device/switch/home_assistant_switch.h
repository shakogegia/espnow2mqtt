#pragma once

#include "../espnow2mqtt_device.h"
#include "esphome/components/switch/switch.h"

namespace esphome::espnow2mqtt_device {

/// Something in Home Assistant that the device turns on and off, such as a light
class HomeAssistantSwitch final : public switch_::Switch, public StateListener, public Parented<Espnow2MqttDevice> {
 public:
  void set_entity_id(const char *entity_id) { this->entity_id_ = entity_id; }
  /// The switch shows what Home Assistant says, so it changes when the action has worked
  void on_state(const std::optional<std::string> &state) override {
    if (state == "on" || state == "off")
      this->publish_state(state == "on");
  }

 protected:
  void write_state(bool state) override {
    this->parent_->call({state ? "homeassistant.turn_on" : "homeassistant.turn_off", this->entity_id_, ""});
  }

  const char *entity_id_{""};
};

}  // namespace esphome::espnow2mqtt_device
