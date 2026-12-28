#pragma once

#include "../espnow2mqtt_device.h"
#include "esphome/components/number/number.h"

namespace esphome::espnow2mqtt_device {

/// A number or an input_number of Home Assistant that the device sets
class HomeAssistantNumber final : public number::Number, public StateListener, public Parented<Espnow2MqttDevice> {
 public:
  void set_entity_id(const char *entity_id) { this->entity_id_ = entity_id; }
  void set_action(const char *action) { this->action_ = action; }
  void on_state(const std::optional<std::string> &state) override {
    this->publish_state(state.has_value() ? parse_number<float>(*state).value_or(NAN) : NAN);
  }

 protected:
  void control(float value) override {
    this->parent_->call(
        {this->action_, this->entity_id_, json::build_json([value](JsonObject root) { root["value"] = value; })});
  }

  const char *entity_id_{""};
  const char *action_{""};
};

}  // namespace esphome::espnow2mqtt_device
