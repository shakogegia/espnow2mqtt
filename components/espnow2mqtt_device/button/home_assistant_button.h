#pragma once

#include "../espnow2mqtt_device.h"
#include "esphome/components/button/button.h"

namespace esphome::espnow2mqtt_device {

/// A button, a scene or a script of Home Assistant that the device starts
class HomeAssistantButton final : public button::Button, public Parented<Espnow2MqttDevice> {
 public:
  void set_entity_id(const char *entity_id) { this->entity_id_ = entity_id; }
  void set_action(const char *action) { this->action_ = action; }

 protected:
  void press_action() override { this->parent_->call({this->action_, this->entity_id_, ""}); }

  const char *entity_id_{""};
  const char *action_{""};
};

}  // namespace esphome::espnow2mqtt_device
