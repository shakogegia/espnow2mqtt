#pragma once

#include "esphome/core/defines.h"

#if defined(USE_ESP32) && defined(USE_MQTT)

#include <mqtt_client.h>
#include <nvs.h>

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>

namespace esphome::espnow2mqtt {

/// If secrets can cross the api, because it has an encryption key.
bool is_api_encrypted();

/// The MQTT server and login that Home Assistant hands over, for firmware that has none in its YAML. ESPHome's MQTT client
/// stays off until there is one. Never logs the user name or the password.
class MqttLogin {
 public:
  /// Starts the MQTT client if flash has a login.
  void setup(nvs_handle_t flash);
  void loop();

  /// Home Assistant has connected from this address, with the bridge's key if it has one.
  void on_home_assistant(std::string address);

  /// Tries a login with an MQTT client of its own, so that a wrong one never replaces one that works. An empty host
  /// means the machine of Home Assistant, also when its address changes later. The login came sealed if nobody could
  /// read it on its way, also without a key for the api.
  void connect(std::string host, int32_t port, std::string username, std::string password, bool came_sealed = false);
  /// Ends a login that never got as far as connect(), with a sentence for the user
  void refuse(std::string error);
  bool is_done() const { return !this->waiting_; }
  /// Why the last connect() failed, in words for the user
  const std::string &error() const { return this->error_; }

 private:
  struct Login {
    std::string host;
    uint16_t port;
    std::string username;
    std::string password;
    bool at_home_assistant;  ///< The host is only its last known address
  };
  /// The client reads the login and writes the result from its own task, so both stay until the client is gone
  struct Trial {
    Login login;
    std::string client_id;
    std::atomic<int> result;
    esp_mqtt_client_handle_t client;
    uint32_t since;
  };

  std::optional<Login> load_();
  bool save_(const Login &login);
  void finish_(std::string error);
  void use_(const Login &login);
  std::string start_trial_(Login login);
  static void on_event_(void *trial, esp_event_base_t base, int32_t id, void *data);

  nvs_handle_t flash_{0};
  std::string home_assistant_;
  std::optional<Login> current_;
  std::optional<Trial> trial_;
  bool waiting_{false};  ///< The caller of connect() has no result yet
  std::string error_;
  std::optional<uint32_t> restart_at_;
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32 && USE_MQTT
