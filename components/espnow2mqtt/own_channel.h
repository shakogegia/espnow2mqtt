#pragma once

#include "esphome/core/defines.h"

#if defined(USE_ESP32) && defined(USE_ESPNOW2MQTT_OWN_CHANNEL)

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "esphome/components/espnow/espnow_component.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"

#include "channel_scan.h"
#include "espnow2mqtt.h"

namespace esphome::espnow2mqtt {

/// The channel of a bridge without Wi-Fi, which no router chooses. Flash keeps it.
class OwnChannel final : public Component, public Parented<espnow::ESPNowComponent> {
 public:
  using ScanDone = std::function<void(const std::string &error)>;

  void set_bridge(Espnow2MqttComponent *bridge) { this->bridge_ = bridge; }
  /// Lets a new bridge take the quietest channel, instead of the one in the YAML
  void set_choose() { this->choose_ = true; }
  /// For a connection that has more reasons to stay on the channel. Each is a sentence, or empty.
  void set_why_stay(std::function<std::string()> why_stay) { this->why_stay_ = std::move(why_stay); }
  /// After set() has changed it
  void set_on_change(std::function<void()> on_change) { this->on_change_ = std::move(on_change); }

  /// Before the first frame, but after the bridge knows its devices
  void start();
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::LATE - 2.0f; }

  uint8_t get() const { return this->channel_; }
  /// Returns an error, or nothing. 12 and 13 are only for somebody who chose them, because not every country allows them.
  std::string set(uint8_t channel);

  /// Listens on all channels. False if somebody waits for that already.
  bool scan(ScanDone done);
  /// Nobody waits for the scan anymore
  void forget_scan() { this->scan_done_ = nullptr; }
  /// How busy each channel is that doesn't overlap with the others, and the bridge's own one
  std::vector<e2m::ChannelLoad> loads() const;

 private:
  /// Moves the radio. False if it refuses the channel.
  bool tune_(uint8_t channel);
  void step_();
  void end_scan_(const std::string &error);

  Espnow2MqttComponent *bridge_{nullptr};
  std::function<std::string()> why_stay_;
  std::function<void()> on_change_;
  uint8_t channel_{0};
  ChannelScan scan_;
  bool choose_{false};  ///< Take the best one after the scan
  ScanDone scan_done_;
  HighFrequencyLoopRequester fast_loop_;
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32 && USE_ESPNOW2MQTT_OWN_CHANNEL
