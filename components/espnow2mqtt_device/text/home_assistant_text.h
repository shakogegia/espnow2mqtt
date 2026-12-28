#pragma once

#include "../espnow2mqtt_device.h"
#include "esphome/components/text/text.h"

namespace esphome::espnow2mqtt_device {

/// A text or an input_text of Home Assistant that the device sets
class HomeAssistantText final : public text::Text, public StateListener, public Parented<Espnow2MqttDevice> {
 public:
  void set_entity_id(const char *entity_id) { this->entity_id_ = entity_id; }
  void set_action(const char *action) { this->action_ = action; }
  void on_state(const std::optional<std::string> &state) override {
    if (state.has_value())
      this->publish_state(*state);
  }

 protected:
  void control(const std::string &value) override {
    this->parent_->call(
        {this->action_, this->entity_id_, json::build_json([&value](JsonObject root) { root["value"] = value; })});
  }

  const char *entity_id_{""};
  const char *action_{""};
};

}  // namespace esphome::espnow2mqtt_device
