#pragma once

#include "esphome/core/defines.h"

#if defined(USE_ESP32) && defined(USE_MQTT)

#include "connection.h"
#ifdef USE_ESPNOW2MQTT_OWN_CHANNEL
#include "own_channel.h"
#endif

namespace esphome::espnow2mqtt {

/// ESPHome's MQTT client, over Wi-Fi or a network cable
class MqttConnection final : public Connection {
 public:
  /// The one in the YAML, which ESPHome sets too
  void set_reboot_timeout(uint32_t reboot_timeout) { this->reboot_timeout_ = reboot_timeout; }

#ifdef USE_ESPNOW2MQTT_OWN_CHANNEL
  /// For a network cable
  void set_channel(OwnChannel *channel) { this->channel_ = channel; }
  bool has_own_channel() const override { return this->channel_ != nullptr; }
#endif

  void set_availability_topic(const std::string &topic) override;
  void start(ConnectionListener *listener) override;
  bool is_connected() const override;
  bool has_network() const override;
  bool is_private() const override;
  void describe(e2m::BridgeHealth &health) const override;
  bool publish(const std::string &topic, const std::string &payload, bool retain) override;
  void subscribe(const std::string &topic) override;
  void unsubscribe(const std::string &topic) override;
  void set_has_other_work(bool has_other_work) override;
  void give_up() override;
  void leave_quietly() override;

 private:
  uint32_t reboot_timeout_{0};
  std::string availability_topic_;
  ConnectionListener *listener_{nullptr};
#ifdef USE_ESPNOW2MQTT_OWN_CHANNEL
  OwnChannel *channel_{nullptr};
#endif
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32 && USE_MQTT
