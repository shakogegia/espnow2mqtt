#pragma once

#include "esphome/core/defines.h"

#if defined(USE_ESP32) && defined(USE_ESPNOW2MQTT_USB)

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "esphome/components/espnow/espnow_component.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"

#include "connection.h"
#include "espnow2mqtt.h"
#include "espnow2mqtt/usb_link.h"

namespace esphome::espnow2mqtt {

/// A USB cable to a computer that has the MQTT connection, on the port of the log. Without Wi-Fi, the bridge also has to
/// choose the channel itself.
class UsbConnection final : public Component, public Connection, public Parented<espnow::ESPNowComponent> {
 public:
  void set_bridge(Espnow2MqttComponent *bridge, BridgeName *name) {
    this->bridge_ = bridge;
    this->name_ = name;
  }
  void loop() override;
  void dump_config() override;
  /// Gets the last messages out before a restart
  void on_safe_shutdown() override;
  float get_setup_priority() const override { return setup_priority::LATE - 2.0f; }

  void set_availability_topic(const std::string &topic) override {}  // the computer gets the name
  void start(ConnectionListener *listener) override;
  bool is_connected() const override { return this->connected_; }
  bool has_network() const override { return this->link_.is_open(); }
  bool is_private() const override { return true; }
  void describe(e2m::BridgeHealth &health) const override;
  bool publish(const std::string &topic, const std::string &payload, bool retain) override;
  void subscribe(const std::string &topic) override;
  void unsubscribe(const std::string &topic) override;
  void give_up() override { this->works_ = false; }
  void leave_quietly() override { this->link_.send(e2m::UsbToComputer::Quiet, {}); }

 private:
  void read_();
  void write_();
  void handle_(const e2m::UsbLink::Event &event);
  void handle_message_(const e2m::UsbMessage &message);
  void handle_request_(e2m::Reader &request);
  void disconnect_();
  void send_(e2m::UsbToComputer type, const std::string &text);
  void send_info_();
  void answer_(uint16_t request, const std::string &error);
  std::string set_channel_(uint8_t channel);

  Espnow2MqttComponent *bridge_{nullptr};
  BridgeName *name_{nullptr};
  ConnectionListener *listener_{nullptr};
  e2m::UsbLink link_;
  std::vector<std::string> topics_;
  bool connected_{false};
  bool works_{true};
  uint8_t channel_{0};
  std::optional<uint16_t> led_request_;  ///< Gets its answer after the LED has blinked
  e2m::Bytes unwritten_;                 ///< The rest of a frame
  uint32_t write_at_{0};
  HighFrequencyLoopRequester fast_loop_;
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32 && USE_ESPNOW2MQTT_USB
