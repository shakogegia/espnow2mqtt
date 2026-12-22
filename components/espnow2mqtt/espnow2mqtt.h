#pragma once

#ifdef USE_ESP32

#include <nvs.h>

#include <cstdint>
#include <optional>
#include <vector>

#include "esphome/components/espnow/espnow_component.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"

#include "espnow2mqtt/bridge.h"

namespace esphome::espnow2mqtt {

/// Connects the radio, MQTT and flash to e2m::Bridge, which holds the protocol. Everything here runs in the main loop.
class Espnow2MqttComponent final : public Component,
                                   public Parented<espnow::ESPNowComponent>,
                                   public espnow::ESPNowUnknownPeerHandler,
                                   public espnow::ESPNowReceivedPacketHandler,
                                   public espnow::ESPNowBroadcastHandler {
 public:
  void add_device(const e2m::Mac &mac, const e2m::Key &key) { this->devices_.push_back({mac, key}); }

  void setup() override;
  void loop() override;
  void dump_config() override;
  void on_shutdown() override { this->save_changed_devices_(); }
  /// After wifi, which starts the driver that setup() reads the MAC address from.
  float get_setup_priority() const override { return setup_priority::LATE - 1.0f; }

  bool on_unknown_peer(const espnow::ESPNowRecvInfo &info, const uint8_t *data, uint16_t size) override {
    return this->handle_frame_(info, data, size);
  }
  bool on_receive(const espnow::ESPNowRecvInfo &info, const uint8_t *data, uint16_t size) override {
    return this->handle_frame_(info, data, size);
  }
  bool on_broadcast(const espnow::ESPNowRecvInfo &info, const uint8_t *data, uint16_t size) override {
    return this->handle_frame_(info, data, size);
  }

 protected:
  struct Device {
    e2m::Mac mac;
    e2m::Key key;
    bool changed{false};  ///< Its last seq is not in flash yet
  };

  struct Reply {
    e2m::Mac address;
    e2m::Bytes frame;
  };

  esp_err_t raise_epoch_();
  e2m::SavedDevice load_device_(const Device &device);
  void save_device_(Device &device, bool with_description);
  void save_changed_devices_();

  bool handle_frame_(const espnow::ESPNowRecvInfo &info, const uint8_t *data, uint16_t size);
  void publish_(const e2m::Message &message, bool retain);
  void queue_discovery_();
  void send_next_reply_();
  void finish_reply_();

  std::vector<Device> devices_;
  std::optional<e2m::Bridge> bridge_;
  std::vector<e2m::Message> discovery_;  ///< Still to publish on this connection
  std::vector<Reply> replies_;           ///< The first one is in the air if reply_in_flight_
  nvs_handle_t nvs_{0};
  e2m::Mac own_mac_{};
  uint32_t epoch_{0};
  uint32_t reply_sent_at_{0};
  bool reply_in_flight_{false};
  bool reply_peer_added_{false};
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
