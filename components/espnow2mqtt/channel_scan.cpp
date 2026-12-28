#include "channel_scan.h"

#if defined(USE_ESP32) && defined(USE_ESPNOW2MQTT_OWN_CHANNEL)

#include <esp_wifi.h>

#include <algorithm>

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::espnow2mqtt {

static const char *const TAG = "espnow2mqtt.channels";

// Routers say that they are there every 102.4 ms. A device sends a frame four times within 190 ms before it looks for the
// bridge elsewhere, so the bridge must be back before that.
static constexpr uint32_t LISTEN_MS = 110;
// For a whole request of a device, with its answer
static constexpr uint32_t PAUSE_MS = 300;
// The driver says when it is done. If not, the bridge has to go back anyway.
static constexpr uint32_t TIMEOUT_MS = 170;

void ChannelScan::on_done(void *arg, esp_event_base_t base, int32_t id, void *data) {
  static_cast<ChannelScan *>(arg)->heard_ = true;
  App.wake_loop_threadsafe();
}

void ChannelScan::start() {
  if (!this->listens_)
    this->listens_ = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_SCAN_DONE, &ChannelScan::on_done, this) == ESP_OK;
  this->survey_ = {};
  this->worked_ = false;
  this->next_ = 1;
  this->since_ = millis();
}

void ChannelScan::stop(uint8_t home) {
  if (this->away_) {
    esp_wifi_scan_stop();
    esp_wifi_clear_ap_list();
    esp_wifi_set_channel(home, WIFI_SECOND_CHAN_NONE);
    this->away_ = false;
  }
  this->next_ = 0;
}

bool ChannelScan::is_ready() const { return millis() - this->since_ >= PAUSE_MS; }

void ChannelScan::leave() {
  wifi_scan_config_t config = {};
  config.channel = this->next_++;
  config.show_hidden = true;
  // Without asking the routers, because that needs the permission of the country on 12 and 13
  config.scan_type = WIFI_SCAN_TYPE_PASSIVE;
  config.scan_time.passive = LISTEN_MS;
  this->heard_ = false;
  this->since_ = millis();
  const esp_err_t err = esp_wifi_scan_start(&config, false);
  this->away_ = err == ESP_OK;
  if (err != ESP_OK)
    ESP_LOGD(TAG, "Can't listen on channel %u: %s", config.channel, esp_err_to_name(err));
}

bool ChannelScan::come_back(uint8_t home) {
  if (!this->heard_) {
    if (millis() - this->since_ < TIMEOUT_MS)
      return false;
    esp_wifi_scan_stop();
  }
  // First of all, because the devices wait
  const esp_err_t err = esp_wifi_set_channel(home, WIFI_SECOND_CHAN_NONE);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Can't return to channel %u, trying again: %s", home, esp_err_to_name(err));
    return false;
  }
  this->away_ = false;
  this->worked_ |= this->heard_;
  this->since_ = millis();
  wifi_ap_record_t network;
  while (esp_wifi_scan_get_ap_record(&network) == ESP_OK) {
    e2m::Mac mac;
    std::copy_n(network.bssid, mac.size(), mac.begin());
    const int second = network.second == WIFI_SECOND_CHAN_ABOVE ? 1 : network.second == WIFI_SECOND_CHAN_BELOW ? -1 : 0;
    this->survey_.add(mac, network.primary, network.rssi, second);
  }
  esp_wifi_clear_ap_list();
  return true;
}

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32 && USE_ESPNOW2MQTT_OWN_CHANNEL
