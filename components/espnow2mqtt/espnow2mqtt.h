#pragma once

#ifdef USE_ESP32

#include <nvs.h>

#include <array>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "esphome/components/espnow/espnow_component.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/core/string_ref.h"

#include "espnow2mqtt/bridge.h"
#include "espnow2mqtt/crypto.h"
#include "chip_temperature.h"
#include "connection.h"
#include "antenna.h"
#include "cable_power.h"
#include "led.h"
#include "long_range.h"
#include "mqtt_login.h"
#include "way_back.h"

namespace esphome::espnow2mqtt {

/// Which name the bridge has in its topics. The MQTT client needs it before it connects, which is before the setup() of
/// Espnow2MqttComponent.
class BridgeName final : public Component {
 public:
  /// From the YAML. Otherwise the name is in flash, and the bridge changes it if another one has it.
  void set_fixed(const char *name) {
    this->name_ = name;
    this->fixed_ = true;
  }
  void set_connection(Connection *connection) { this->connection_ = connection; }
  void setup() override;
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI + 1.0f; }

  const std::string &get() const { return this->name_; }
  bool is_fixed() const { return this->fixed_; }

 protected:
  std::string name_{e2m::kDefaultBridgeName};
  bool fixed_{false};
  Connection *connection_{nullptr};
};

/// Connects the radio, the MQTT server and flash to e2m::Bridge, which holds the protocol. Everything here runs in the main loop.
class Espnow2MqttComponent final : public Component,
                                   public Parented<espnow::ESPNowComponent>,
                                   public espnow::ESPNowUnknownPeerHandler,
                                   public espnow::ESPNowReceivedPacketHandler,
                                   public espnow::ESPNowBroadcastHandler,
                                   public ConnectionListener {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  void set_name(BridgeName *name) { this->name_ = name; }
  void set_connection(Connection *connection) { this->connection_ = connection; }
  void set_antenna(Antenna *antenna) { this->antenna_ = antenna; }
#ifdef USE_ESPNOW2MQTT_LONG_RANGE
  void set_long_range(LongRange *long_range) { this->long_range_ = long_range; }
#endif
  /// The key as base64, from the YAML
  void set_config_backup_key(const char *key) { this->config_backup_key_ = key; }
  /// The LED's pin from the YAML
  void set_led_pin(GPIOPin *pin) { this->led_.set_fixed_pin(pin); }
  void set_color_led_pin(uint8_t pin) { this->led_.set_fixed_color_pin(pin); }
  /// For Home Assistant. Blinks the LED on this pin and then keeps it, or none if the pin is negative. led_done() tells
  /// when led_error() has the result, which is a sentence for the user or empty.
  void set_led(int32_t pin, bool inverted) { this->led_.set_pin(pin, inverted, false); }
  /// The same for an LED that takes its color as data, such as a WS2812
  void set_color_led(int32_t pin) { this->led_.set_pin(pin, false, true); }
  bool led_done() const { return this->led_.is_done(); }
  const std::string &led_error() const { return this->led_.error(); }
  /// For Home Assistant. Switches the antenna with the pins that have to be low and those that have to be high, for a
  /// minute. The same pins again within that minute keep them, and no pins at all let go of those before. If it returns
  /// false, antenna_error() has a sentence for the user.
  template<typename T> bool set_antenna(const T &low, const T &high) {
    return this->switch_antenna_({low.begin(), low.end()}, {high.begin(), high.end()});
  }
  const std::string &antenna_error() const { return this->antenna_error_; }
  /// For Home Assistant. Changes the key while the bridge runs, and keeps it in flash. If it returns false,
  /// backup_key_error() has a sentence for the user.
  bool set_backup_key(const std::string &base64);
  const std::string &backup_key_error() const { return this->backup_key_error_; }
  /// For Home Assistant, before it sends a secret through an action of its own, whose arguments everything there can
  /// read: the public key that seals one secret, as base64. It works once, within a minute. The methods with sealed in
  /// their name take what e2m::seal_secret() makes with it, and otherwise do what the ones without it do.
  std::string seal_key();
  /// The address that the bridge has in its topics, as 12 hex digits. Home Assistant gets it with the key, so that it
  /// knows whose actions it runs: ESPHome names them after the config, which can have any name.
  std::string mac_address() const;
  bool set_backup_key_sealed(const std::string &sealed);
  /// For Home Assistant, on a bridge without devices: takes the name, and with it the backup, of a dead bridge, and
  /// restarts. If it returns false, rename_error() has a sentence for the user.
  bool rename(const std::string &name);
  const std::string &rename_error() const { return this->rename_error_; }
  /// For Home Assistant, before the bridge changes from Wi-Fi to a USB cable or the other way round, with the firmware
  /// for it: it goes back to this one if it doesn't get to MQTT. If it returns false, switch_error() has a sentence for
  /// the user.
  bool prepare_switch();
  const std::string &switch_error() const { return this->switch_error_; }
#ifdef USE_ESPNOW2MQTT_OWN_CHANNEL
  /// For Home Assistant, on a bridge without Wi-Fi. If it returns false, channel_error() has a sentence for the user.
  bool set_channel(int32_t channel);
  const std::string &channel_error() const { return this->channel_error_; }
  /// Listens how busy the channels are. scan_done() tells when scan_error() has the result, and channel_loads() then has
  /// the channel, the number of networks and how busy they are, for each one.
  void scan_channels();
  bool scan_done() const { return !this->scans_; }
  const std::string &scan_error() const { return this->scan_error_; }
  std::vector<std::array<uint16_t, 3>> channel_loads() const;
#endif
  /// For a bridge that chooses its channel itself. Between the first two of these, no frame goes in or out. The first one
  /// returns false if the bridge has to answer a device first.
  bool leave_channel();
  void return_to_channel();
  /// Why it should not leave now, as a sentence for the user, or nothing
  std::string why_stay_on_channel() const;
  bool is_updating() const { return this->bridge_ && this->bridge_->is_updating(); }
  /// It is on another channel for good
  void changed_channel();
  bool has_devices() { return !this->saved_devices_().empty(); }
  /// Before the download of any new firmware
  void begin_update() { this->way_back_.overwrite_old(); }
  /// The other firmware didn't arrive
  void cancel_switch() { this->way_back_.stay(); }

  /// After wifi, which starts the driver that setup() reads the MAC address from.
  float get_setup_priority() const override { return setup_priority::LATE - 1.0f; }

#ifdef USE_MQTT
  /// Keeps the MQTT client off until flash has a login. The methods below need this.
  void set_mqtt_login_from_home_assistant() { this->login_.emplace(); }
  /// For the api's on_client_connected
  void on_api_client(StringRef info, StringRef address);
  /// Tries a login, and keeps it if it works. mqtt_login_done() tells when mqtt_login_error() has the result, which is a
  /// sentence for the user or empty.
  void connect_mqtt(std::string host, int32_t port, std::string username, std::string password);
  void connect_mqtt_sealed(const std::string &sealed);
  bool mqtt_login_done() const { return !this->login_ || this->login_->is_done(); }
  std::string mqtt_login_error() const;
#endif

  void on_mqtt_connect() override;
  void on_mqtt_disconnect() override;
  void on_mqtt_message(StringRef topic, StringRef payload) override;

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
  struct Answer {
    e2m::Frame frame;
    bool insists;                ///< If the device doesn't confirm it, it goes out again with the other power
    std::optional<Power> power;  ///< Not the usual one
  };
  struct Outgoing {
    std::variant<e2m::Publish, Answer> item;
    uint32_t since;
  };
  /// Frames that one sender repeats and the bridge ignores for one reason
  struct Ignored {
    e2m::Mac source;
    e2m::Error reason;
    uint32_t since;    ///< The last line in the log
    uint32_t repeats;  ///< After that line
  };

  /// After a start that failed: starts again later, unless too many have failed in a row.
  void retry_start_();
  esp_err_t open_flash_();
  std::vector<e2m::Mac> saved_devices_();
  std::optional<e2m::SavedDevice> load_device_(const e2m::Mac &mac);
  esp_err_t check_room_(size_t blob_size);
  bool save_device_(const e2m::DeviceRecord &record);
  void erase_device_(const e2m::Mac &mac);
  esp_err_t erase_devices_();
  e2m::Bytes load_settings_(const e2m::Mac &mac);
  void save_settings_(const e2m::SettingsRecord &record);
  esp_err_t save_setting_(const char *name, uint32_t value);
  bool save_name_(const std::string &name);
  void load_links_();
  void save_links_(const char *key, const std::string &links);
  void load_backup_key_();
  bool set_backup_key_(const std::string &base64, bool is_private);
  /// The secret in what came sealed with the key from seal_key(), if it is for this purpose
  std::optional<e2m::Bytes> open_sealed_(std::string_view purpose, const std::string &sealed);
  bool restore_(const e2m::Backup &backup);

  bool handle_frame_(const espnow::ESPNowRecvInfo &info, const uint8_t *data, uint16_t size);
  void log_ignored_(const uint8_t *source, const e2m::Effects &effects);
  void log_repeats_();

  void carry_out_(e2m::Effects effects, bool insists = false);
  void follow_topics_(const e2m::Effects &effects);
  bool listens_to_(const std::string &topic) const;
  void subscribe_(const std::string &topic);
  void unsubscribe_(const std::string &topic);
  void enqueue_message_(e2m::Publish message);
  bool is_queue_full_() const;
  void drain_queue_();
  Power power_of_(const Answer &answer) const;
  void send_(Answer answer);
  void on_sent_(bool confirmed);
  void finish_send_();
  bool hears_long_range_() const;
  void publish_health_();
  bool has_low_power_() const;
  void keep_channel_(uint8_t channel);
  LedSignal led_signal_();
  bool switch_antenna_(const std::vector<int32_t> &low, const std::vector<int32_t> &high);

  BridgeName *name_{nullptr};
  Connection *connection_{nullptr};
  Antenna *antenna_{nullptr};
  std::string antenna_error_;
  WayBack way_back_;
  std::string switch_error_;
  Led led_;
  ChipTemperature temperature_;
  std::optional<uint32_t> cut_off_since_;  ///< No network or no MQTT
#ifdef USE_MQTT
  std::optional<MqttLogin> login_;
#endif
  std::optional<e2m::Bridge> bridge_;
  std::vector<std::string> topics_;  ///< What the connection subscribes to for us
  /// In the order of the effects, so an answer waits until the messages before it have left
  std::vector<Outgoing> queue_;
  std::vector<Ignored> ignored_;
  size_t queued_bytes_{0};              ///< Of the messages in queue_
  bool mqtt_away_{true};
  std::optional<e2m::Mac> sending_to_;  ///< Where the frames that espnow has go to
  uint8_t sending_{0};                  ///< How many it has
  std::deque<Answer> in_the_air_;       ///< These
  uint32_t sending_since_{0};
  bool is_away_{false};  ///< On another channel for a moment
  bool peer_added_{false};
  e2m::Rate sending_rate_{};   ///< Of all of them
  bool sending_far_{false};    ///< The same, in Long Range mode
  Power sending_power_{};      ///< The same
#ifdef USE_ESPNOW2MQTT_OWN_CHANNEL
  std::string channel_error_;
  std::string scan_error_;
  bool scans_{false};
#endif
#ifdef USE_ESPNOW2MQTT_LONG_RANGE
  LongRange *long_range_{nullptr};
#endif
  std::optional<CablePower> power_;  ///< Only on a cable
  uint32_t on_air_since_{0};  ///< In microseconds, for the first frame that has not left yet
  nvs_handle_t settings_{0};
  nvs_handle_t devices_{0};
  nvs_handle_t waiting_{0};  ///< The settings that wait for a device
  size_t devices_at_boot_{0};
  std::optional<uint32_t> health_at_;  ///< On this connection
  bool keys_lost_{false};
  e2m::Mac own_mac_{};
  uint32_t epoch_{0};           // the first of this boot
  uint32_t reserved_epoch_{0};  // the highest that this boot may use, as in flash
  uint32_t boots_{0};
  uint32_t keys_{0};  ///< Whose keys are in flash, a KEYS_ constant
  const char *config_backup_key_{nullptr};
  std::optional<e2m::BackupKey> backup_key_;
  std::string backup_key_error_;
  std::optional<e2m::KeyPair> seal_pair_;
  uint32_t seal_made_{0};
  std::string rename_error_;
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
