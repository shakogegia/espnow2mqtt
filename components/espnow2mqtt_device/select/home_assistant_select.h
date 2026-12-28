#pragma once

#include "../espnow2mqtt_device.h"
#include "esphome/components/select/select.h"

namespace esphome::espnow2mqtt_device {

/// A select or an input_select of Home Assistant that the device sets
class HomeAssistantSelect final : public select::Select, public StateListener, public Parented<Espnow2MqttDevice> {
 public:
  void set_entity_id(const char *entity_id) { this->entity_id_ = entity_id; }
  void set_action(const char *action) { this->action_ = action; }
  /// An option that the YAML doesn't have stays out, and so does "unavailable"
  void on_state(const std::optional<std::string> &state) override {
    if (state.has_value() && this->has_option(*state))
      this->publish_state(*state);
  }

 protected:
  void control(size_t index) override {
    const char *option = this->option_at(index);
    this->parent_->call(
        {this->action_, this->entity_id_, json::build_json([option](JsonObject root) { root["option"] = option; })});
  }

  const char *entity_id_{""};
  const char *action_{""};
};

}  // namespace esphome::espnow2mqtt_device
