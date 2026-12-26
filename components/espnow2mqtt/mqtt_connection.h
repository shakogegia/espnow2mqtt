#pragma once

#include "esphome/core/defines.h"

#if defined(USE_ESP32) && defined(USE_MQTT)

#include "connection.h"

namespace esphome::espnow2mqtt {

/// ESPHome's MQTT client, over Wi-Fi
class MqttConnection final : public Connection {
 public:
  void set_availability_topic(const std::string &topic) override;
  void start(ConnectionListener *listener) override;
  bool is_connected() const override;
  bool has_network() const override;
  bool is_private() const override;
  void describe(e2m::BridgeHealth &health) const override;
  bool publish(const std::string &topic, const std::string &payload, bool retain) override;
  void subscribe(const std::string &topic) override;
  void unsubscribe(const std::string &topic) override;
  void give_up() override;
  void leave_quietly() override;

 private:
  std::string availability_topic_;
  ConnectionListener *listener_{nullptr};
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32 && USE_MQTT
