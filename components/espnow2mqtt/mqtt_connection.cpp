#include "mqtt_connection.h"

#if defined(USE_ESP32) && defined(USE_MQTT)

#include <algorithm>

#include <esp_wifi.h>

#include "esphome/components/mqtt/mqtt_client.h"
#include "esphome/components/network/util.h"

#include "mqtt_login.h"

namespace esphome::espnow2mqtt {

// ESPHome restarts after 15 minutes without the server, in case that only its own client hangs. That would interrupt what
// the bridge does by itself, and lose what the devices have told it meanwhile.
static constexpr uint32_t PATIENT_REBOOT_TIMEOUT_MS = 24 * 60 * 60 * 1000;

void MqttConnection::set_availability_topic(const std::string &topic) {
  this->availability_topic_ = topic;
  // A planned reboot disconnects cleanly, and then the broker drops the will, so the shutdown message says the same
  auto *client = mqtt::global_mqtt_client;
  client->set_birth_message({.topic = topic, .payload = "online", .qos = 0, .retain = true});
  client->set_last_will({.topic = topic, .payload = "offline", .qos = 0, .retain = true});
  client->set_shutdown_message({.topic = topic, .payload = "offline", .qos = 0, .retain = true});
}

void MqttConnection::start(ConnectionListener *listener) {
  this->listener_ = listener;
#ifdef USE_ESPNOW2MQTT_OWN_CHANNEL
  if (this->channel_ != nullptr)
    this->channel_->start();
#endif
  auto *client = mqtt::global_mqtt_client;
  client->set_on_connect([listener](bool session_present) { listener->on_mqtt_connect(); });
  client->set_on_disconnect([listener](mqtt::MQTTClientDisconnectReason reason) { listener->on_mqtt_disconnect(); });
  // mqtt's wait_for_connection option connects before this
  if (client->is_connected())
    listener->on_mqtt_connect();
}

bool MqttConnection::is_connected() const { return mqtt::global_mqtt_client->is_connected(); }

bool MqttConnection::has_network() const { return network::is_connected(); }

bool MqttConnection::is_private() const { return is_api_encrypted(); }

void MqttConnection::describe(e2m::BridgeHealth &health) const {
#ifdef USE_ESPNOW2MQTT_OWN_CHANNEL
  if (this->channel_ != nullptr) {
    health.channel = this->channel_->get();
    health.max_channel = e2m::kMaxChannel;
    return;
  }
#endif
  wifi_ap_record_t router;
  if (esp_wifi_sta_get_ap_info(&router) == ESP_OK) {
    health.wifi_rssi = router.rssi;
    health.channel = router.primary;
  }
}

bool MqttConnection::publish(const std::string &topic, const std::string &payload, bool retain) {
  return mqtt::global_mqtt_client->publish(topic, payload, 0, retain);
}

void MqttConnection::subscribe(const std::string &topic) {
  mqtt::global_mqtt_client->subscribe(
      topic, [this](StringRef from, StringRef payload) { this->listener_->on_mqtt_message(from, payload); });
}

void MqttConnection::unsubscribe(const std::string &topic) { mqtt::global_mqtt_client->unsubscribe(topic); }

void MqttConnection::set_has_other_work(bool has_other_work) {
  if (this->reboot_timeout_ == 0)
    return;  // never
  mqtt::global_mqtt_client->set_reboot_timeout(
      has_other_work ? std::max(this->reboot_timeout_, PATIENT_REBOOT_TIMEOUT_MS) : this->reboot_timeout_);
}

void MqttConnection::give_up() {
  this->publish(this->availability_topic_, "offline", true);
  mqtt::global_mqtt_client->disable();
}

void MqttConnection::leave_quietly() { mqtt::global_mqtt_client->disable_shutdown_message(); }

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32 && USE_MQTT
