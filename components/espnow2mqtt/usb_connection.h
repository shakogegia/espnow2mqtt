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

#include "channel_scan.h"
#include "connection.h"
#include "espnow2mqtt.h"
#include "espnow2mqtt/usb_link.h"

namespace esphome::espnow2mqtt {

/// Writes a new firmware. In ota/, for a bridge that gets its updates from the computer. Each function returns an error, or
/// nothing.
class UsbUpdater {
 public:
  /// Where the computer finds new versions
  virtual const char *manifest() const = 0;
  /// The size in bytes, and the MD5 as 32 hex digits
  virtual std::string start(uint32_t size, const std::string &md5) = 0;
  virtual std::string write(uint32_t offset, e2m::ByteView data) = 0;
  /// Restarts the bridge with the new firmware
  virtual std::string finish() = 0;
  virtual void stop() = 0;
  virtual bool is_running() const = 0;
};

/// A USB cable to a computer that has the MQTT connection, on the port of the log. Without Wi-Fi, the bridge also has to
/// choose the channel itself.
class UsbConnection final : public Component, public Connection, public Parented<espnow::ESPNowComponent> {
 public:
  void set_bridge(Espnow2MqttComponent *bridge, BridgeName *name) {
    this->bridge_ = bridge;
    this->name_ = name;
  }
  void set_update(UsbUpdater *updater) { this->updater_ = updater; }
  /// Lets a new bridge take the quietest channel, instead of the one in the YAML
  void set_choose_channel() { this->choose_channel_ = true; }
  void loop() override;
  void dump_config() override;
  /// Gets the last messages out before a restart
  void on_safe_shutdown() override;
  float get_setup_priority() const override { return setup_priority::LATE - 2.0f; }

  void set_availability_topic(const std::string &topic) override {}  // the computer gets the name
  void start(ConnectionListener *listener) override;
  bool is_connected() const override { return this->connected_; }
  bool is_cable() const override { return true; }
  bool has_network() const override { return this->link_.is_open(); }
  bool is_private() const override { return true; }
  void describe(e2m::BridgeHealth &health) const override;
  bool publish(const std::string &topic, const std::string &payload, bool retain) override;
  void subscribe(const std::string &topic) override;
  void unsubscribe(const std::string &topic) override;
  bool takes_filters() const override { return this->takes_filters_; }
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
  void scan_();
  void end_scan_(const std::string &error);
  void send_channels_();
  std::string update_(e2m::UsbRequest request, e2m::Reader &fields);
  void stay_();

  Espnow2MqttComponent *bridge_{nullptr};
  BridgeName *name_{nullptr};
  UsbUpdater *updater_{nullptr};
  ConnectionListener *listener_{nullptr};
  e2m::UsbLink link_;
  std::vector<std::string> topics_;
  bool connected_{false};
  bool takes_filters_{false};  ///< An older integration refuses them
  bool works_{true};
  uint8_t channel_{0};
  ChannelScan channels_;
  bool choose_channel_{false};            ///< Take the best one after the scan
  std::optional<uint16_t> scan_request_;  ///< Gets its answer after the scan
  bool low_power_{false};
  bool is_leaving_{false};  ///< The firmware that arrives is for Wi-Fi
  std::optional<uint16_t> led_request_;  ///< Gets its answer after the LED has blinked
  e2m::Bytes unwritten_;                 ///< The rest of a frame
  uint64_t write_at_{0};
  HighFrequencyLoopRequester fast_loop_;
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32 && USE_ESPNOW2MQTT_USB
