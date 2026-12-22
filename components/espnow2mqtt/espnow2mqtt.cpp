#include "espnow2mqtt.h"

#ifdef USE_ESP32

#include <esp_now.h>
#include <esp_wifi.h>

#include <algorithm>
#include <cinttypes>
#include <utility>

#include "esphome/components/mqtt/mqtt_client.h"
#include "esphome/core/application.h"
#include "esphome/core/log.h"

namespace esphome::espnow2mqtt {

static const char *const TAG = "espnow2mqtt";

static constexpr uint32_t SAVE_INTERVAL_MS = 5 * 60 * 1000;
static constexpr uint32_t REPLY_TIMEOUT_MS = 10 * 1000;

// NVS layout: "epoch" is a u32. "<mac>" is a DeviceRecord and "<mac>.d" the encoded description.
static constexpr const char *NVS_NAMESPACE = "espnow2mqtt";
static constexpr const char *NVS_EPOCH = "epoch";

struct DeviceRecord {
  e2m::Key key;
  e2m::Seq last_seq;
};

static std::string description_name(const e2m::Mac &mac) { return e2m::mac_text(mac) + ".d"; }

static bool is_foreign(e2m::Error error) {
  return error == e2m::Error::BadMagic || error == e2m::Error::Truncated || error == e2m::Error::TooLarge;
}

void Espnow2MqttComponent::setup() {
  // ESP-NOW peers use the station interface, so this is the address that devices see
  esp_err_t err = esp_wifi_get_mac(WIFI_IF_STA, this->own_mac_.data());
  if (err == ESP_OK)
    err = this->raise_epoch_();
  if (err != ESP_OK) {
    // Sending without a new epoch would repeat nonces
    ESP_LOGE(TAG, "Setup failed: %s", esp_err_to_name(err));
    this->mark_failed();
    return;
  }

  this->bridge_.emplace(this->own_mac_, this->epoch_);
  for (const auto &device : this->devices_)
    this->bridge_->add_device(device.mac, device.key, this->load_device_(device));

  this->parent_->register_unknown_peer_handler(this);
  this->parent_->register_receive_handler(this);
  this->parent_->register_broadcast_handler(this);

  mqtt::global_mqtt_client->set_on_connect([this](bool session_present) { this->queue_discovery_(); });
  // mqtt's wait_for_connection option connects before this setup()
  if (mqtt::global_mqtt_client->is_connected())
    this->queue_discovery_();

  this->set_interval(SAVE_INTERVAL_MS, [this]() { this->save_changed_devices_(); });
}

void Espnow2MqttComponent::dump_config() {
  char mac[MAC_ADDRESS_PRETTY_BUFFER_SIZE];
  format_mac_addr_upper(this->own_mac_.data(), mac);
  ESP_LOGCONFIG(TAG,
                "espnow2mqtt:\n"
                "  Bridge address: %s\n"
                "  Epoch: %" PRIu32 "\n"
                "  Devices: %zu",
                mac, this->epoch_, this->devices_.size());
}

void Espnow2MqttComponent::loop() {
  if (!this->discovery_.empty()) {
    // One message per loop. QoS 0 needs no copy in RAM, and a lost connection starts the list again.
    const e2m::Message &message = this->discovery_.front();
    if (mqtt::global_mqtt_client->publish(message.topic, message.payload, 0, true))
      this->discovery_.erase(this->discovery_.begin());
  }
  if (!this->reply_in_flight_ && !this->replies_.empty())
    this->send_next_reply_();
  if (this->discovery_.empty() && (this->reply_in_flight_ || this->replies_.empty()))
    this->disable_loop();
}

// Frames

bool Espnow2MqttComponent::handle_frame_(const espnow::ESPNowRecvInfo &info, const uint8_t *data, uint16_t size) {
  const e2m::ByteView frame(data, size);
  const auto header = e2m::peek_header(frame);
  if (!header && is_foreign(header.error()))
    return false;

  char source[MAC_ADDRESS_PRETTY_BUFFER_SIZE];
  format_mac_addr_upper(info.src_addr, source);

  // No Ack makes the device send the frame again, so nothing is lost while MQTT is away
  if (!mqtt::global_mqtt_client->is_connected() || !this->discovery_.empty()) {
    ESP_LOGD(TAG, "%s: MQTT is not ready, dropped the frame", source);
    return true;
  }
  if (this->reply_in_flight_ && millis() - this->reply_sent_at_ > REPLY_TIMEOUT_MS) {
    // espnow loses a send report when its queue is full, and then never sends again
    ESP_LOGE(TAG, "ESP-NOW stopped sending, restarting");
    App.safe_reboot();
  }

  auto received = this->bridge_->receive(frame);
  if (!received) {
    ESP_LOGD(TAG, "%s: dropped the frame, %s", source, e2m::error_name(received.error()));
    return true;
  }
  ESP_LOGD(TAG, "%s: %d dBm, %zu messages", source, info.rx_ctrl->rssi, received->messages.size());

  for (const auto &message : received->discovery)
    this->publish_(message, true);
  for (const auto &message : received->messages)
    this->publish_(message, false);

  for (auto &device : this->devices_) {
    if (device.mac != received->device)
      continue;
    device.changed = true;
    if (received->description_changed)
      this->save_device_(device, true);
  }

  // Sent from loop(): a peer added in here would make espnow deliver this frame a second time
  Reply reply{.address = {}, .frame = std::move(received->reply)};
  std::copy_n(info.src_addr, reply.address.size(), reply.address.begin());
  this->replies_.push_back(std::move(reply));
  this->enable_loop();
  return true;
}

void Espnow2MqttComponent::publish_(const e2m::Message &message, bool retain) {
  // The Ack makes the device forget the event. QoS 1 keeps a copy here until the broker confirms it.
  if (!mqtt::global_mqtt_client->publish(message.topic, message.payload, 1, retain))
    ESP_LOGW(TAG, "Lost a message for %s, MQTT could not queue it", message.topic.c_str());
}

void Espnow2MqttComponent::queue_discovery_() {
  this->discovery_ = this->bridge_->discovery();
  this->enable_loop();
}

// Replies go out one at a time, so at most one peer slot is in use and two replies never share a peer.
void Espnow2MqttComponent::send_next_reply_() {
  const Reply &reply = this->replies_.front();
  this->reply_in_flight_ = true;
  this->reply_sent_at_ = millis();
  this->reply_peer_added_ = !esp_now_is_peer_exist(reply.address.data());
  esp_err_t err = this->reply_peer_added_ ? this->parent_->add_peer(reply.address.data()) : ESP_OK;
  if (err == ESP_OK)
    err = this->parent_->send(reply.address.data(), reply.frame, [this](esp_err_t status) { this->finish_reply_(); });
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Reply not sent: %s", LOG_STR_ARG(espnow::espnow_error_to_str(err)));
    this->finish_reply_();
  }
}

void Espnow2MqttComponent::finish_reply_() {
  if (this->reply_peer_added_)
    this->parent_->del_peer(this->replies_.front().address.data());
  this->replies_.erase(this->replies_.begin());
  this->reply_in_flight_ = false;
  this->enable_loop();
}

// Flash

esp_err_t Espnow2MqttComponent::raise_epoch_() {
  esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &this->nvs_);
  if (err != ESP_OK)
    return err;
  err = nvs_get_u32(this->nvs_, NVS_EPOCH, &this->epoch_);
  if (err == ESP_ERR_NVS_NOT_FOUND) {
    ESP_LOGW(TAG, "No saved epoch. If this bridge ran before, its flash was erased: give every device a new key");
  } else if (err != ESP_OK) {
    return err;
  }
  this->epoch_++;
  err = nvs_set_u32(this->nvs_, NVS_EPOCH, this->epoch_);
  return err == ESP_OK ? nvs_commit(this->nvs_) : err;
}

e2m::SavedDevice Espnow2MqttComponent::load_device_(const Device &device) {
  e2m::SavedDevice saved;
  DeviceRecord record;
  size_t size = sizeof(record);
  esp_err_t err = nvs_get_blob(this->nvs_, e2m::mac_text(device.mac).c_str(), &record, &size);
  // A new key is a new pairing, and the old record says nothing about it
  if (err != ESP_OK || size != sizeof(record) || record.key.bytes != device.key.bytes)
    return saved;
  saved.last_seq = record.last_seq;

  const std::string name = description_name(device.mac);
  size = 0;
  if (nvs_get_blob(this->nvs_, name.c_str(), nullptr, &size) == ESP_OK) {
    saved.description.resize(size);
    if (nvs_get_blob(this->nvs_, name.c_str(), saved.description.data(), &size) != ESP_OK)
      saved.description.clear();
  }
  return saved;
}

void Espnow2MqttComponent::save_device_(Device &device, bool with_description) {
  const auto saved = this->bridge_->saved(device.mac);
  if (!saved || !saved->last_seq)
    return;
  esp_err_t err = ESP_OK;
  if (with_description) {
    err = nvs_set_blob(this->nvs_, description_name(device.mac).c_str(), saved->description.data(),
                       saved->description.size());
  }
  if (err == ESP_OK) {
    const DeviceRecord record{device.key, *saved->last_seq};
    err = nvs_set_blob(this->nvs_, e2m::mac_text(device.mac).c_str(), &record, sizeof(record));
  }
  if (err == ESP_OK)
    err = nvs_commit(this->nvs_);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Saving %s failed: %s", e2m::mac_text(device.mac).c_str(), esp_err_to_name(err));
    return;
  }
  device.changed = false;
}

void Espnow2MqttComponent::save_changed_devices_() {
  for (auto &device : this->devices_) {
    if (device.changed)
      this->save_device_(device, false);
  }
}

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
