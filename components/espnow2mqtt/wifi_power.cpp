#include "wifi_power.h"

#if defined(USE_ESP32) && defined(USE_WIFI)

#include <esp_netif.h>
#include <esp_wifi.h>
#include <nvs.h>

#include "esphome/components/wifi/wifi_component.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::espnow2mqtt {

static const char *const TAG = "espnow2mqtt.wifi";

static constexpr const char *NVS_SETTINGS = "espnow2mqtt";
static constexpr const char *NVS_POWER = "wifi_power";
static constexpr const char *NVS_REASONS[] = {"fail_full", "fail_low"};

// In quarters of a dBm: 20 and 8.5 dBm
static constexpr int8_t FULL_POWER = 80;
static constexpr int8_t LOW_POWER = 34;

// The install page gives up after 30 s
static constexpr uint32_t ADDRESS_TIMEOUT_MS = 10 * 1000;

// ESP-IDF has no such reason
static constexpr uint8_t REASON_NO_ADDRESS = 255;

#ifdef USE_IMPROV_SERIAL
// With the Wi-Fi in its YAML, ESPHome tries until it works, and some boards need that. After the install page, it gives
// up at the third attempt, long before the 30 s that it also allows. It has no setting for that, and only this gets at
// the number of attempts.
template<auto MEMBER> struct AttemptsAccess {
  friend auto attempts_of_wifi() { return MEMBER; }
};
auto attempts_of_wifi();
template struct AttemptsAccess<&wifi::WiFiComponent::connect_attempts_>;
#endif

void WifiPower::setup() {
  nvs_handle_t settings;
  if (nvs_open(NVS_SETTINGS, NVS_READONLY, &settings) == ESP_OK) {
    uint8_t power;
    if (nvs_get_u8(settings, NVS_POWER, &power) == ESP_OK && power <= static_cast<uint8_t>(Power::LOW))
      this->saved_ = static_cast<Power>(power);
    for (int i = 0; i < 2; i++) {
      if (nvs_get_u8(settings, NVS_REASONS[i], &this->saved_reasons_[i]) == ESP_OK)
        this->reasons_[i] = this->saved_reasons_[i];
    }
    nvs_close(settings);
  }
  this->choice_.set_proven(this->saved_);

  esp_err_t err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &WifiPower::on_event_, this);
  if (err == ESP_OK)
    err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &WifiPower::on_event_, this);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Can't watch the Wi-Fi: %s", esp_err_to_name(err));
    this->mark_failed();
    return;
  }
  // wifi has started the radio by now
  if (this->choice_.current() == Power::LOW)
    this->apply_();
}

void WifiPower::dump_config() {
  ESP_LOGCONFIG(TAG, "Wi-Fi power: %s", this->choice_.current() == Power::LOW ? "low" : "full");
  // The console of the install page restarts the board, so this is what people can copy from it
  for (int i = 0; i < 2; i++) {
    if (this->reasons_[i] != 0)
      ESP_LOGCONFIG(TAG, "  Couldn't join before at %s power: reason=%u", i == 1 ? "low" : "full",
                    this->reasons_[i].load());
  }
}

void WifiPower::loop() {
  const uint32_t joined_at = this->joined_at_;
  if (joined_at != 0 && millis() - joined_at > ADDRESS_TIMEOUT_MS) {
    // The router hears us too badly to give us an address. This also changes a connection that exists.
    this->joined_at_ = 0;
    this->failed_(REASON_NO_ADDRESS);
  }

  // The install page takes back a network that didn't work
  const bool has_network = wifi::global_wifi_component->has_sta();
  if (!has_network && this->had_network_)
    this->switch_if_(this->choice_.restart());
  this->had_network_ = has_network;

#ifdef USE_IMPROV_SERIAL
  uint8_t &attempts = wifi::global_wifi_component->*attempts_of_wifi();
  if (attempts > 1)
    attempts = 1;
#endif

  if (this->has_address_.exchange(false)) {
    this->choice_.joined();
    const Power power = this->choice_.current();
    if (power == Power::LOW)
      ESP_LOGW(TAG, "Joined the Wi-Fi at low power, because full power failed. The range is shorter");
    if (power != this->saved_) {
      this->saved_ = power;  // Also after an error, or every connection would try again
      this->save_(NVS_POWER, static_cast<uint8_t>(power));
    }
  }

  // Later failures say little about the board, and a router that is off for days would wear the flash
  if (!this->choice_.proven()) {
    for (int i = 0; i < 2; i++) {
      const uint8_t reason = this->reasons_[i];
      if (reason != this->saved_reasons_[i]) {
        this->saved_reasons_[i] = reason;
        this->save_(NVS_REASONS[i], reason);
      }
    }
  }
}

// In the event task

void WifiPower::on_event_(void *self, esp_event_base_t base, int32_t id, void *data) {
  auto *that = static_cast<WifiPower *>(self);
  if (base == IP_EVENT) {
    that->joined_at_ = 0;
    that->has_address_ = true;
    return;
  }
  switch (id) {
    case WIFI_EVENT_STA_START:
      // The driver forgets the power when it stops
      that->apply_();
      break;
    case WIFI_EVENT_STA_CONNECTED: {
      // Without credentials at the start, ESPHome never sets power_save_mode, and then ESP-NOW packets get lost
      esp_wifi_set_ps(WIFI_PS_NONE);
      const uint32_t now = millis();
      that->joined_at_ = now == 0 ? 1 : now;
      break;
    }
    case WIFI_EVENT_STA_DISCONNECTED:
      that->on_disconnected_(static_cast<wifi_event_sta_disconnected_t *>(data)->reason);
      break;
    default:
      break;
  }
}

void WifiPower::on_disconnected_(uint8_t reason) {
  this->joined_at_ = 0;
  switch (reason) {
    // We left
    case WIFI_REASON_ASSOC_LEAVE:
    case WIFI_REASON_STA_LEAVING:
    case WIFI_REASON_ROAMING:
      return;
    // The router is gone or restarts, unless this board never reached it
    case WIFI_REASON_AUTH_LEAVE:
    case WIFI_REASON_BEACON_TIMEOUT:
    case WIFI_REASON_NO_AP_FOUND:
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
      if (this->choice_.proven())
        return;
      break;
    default:
      break;
  }
  this->failed_(reason);
}

// In both

void WifiPower::failed_(uint8_t reason) {
  const bool low = this->choice_.current() == Power::LOW;
  this->reasons_[low] = reason;
  ESP_LOGW(TAG, "Couldn't join at %s power: reason=%u", low ? "low" : "full", reason);
  this->switch_if_(this->choice_.failed());
}

void WifiPower::switch_if_(bool changed) {
  if (!changed)
    return;
  ESP_LOGW(TAG, "Trying the Wi-Fi at %s power", this->choice_.current() == Power::LOW ? "low" : "full");
  this->apply_();
}

void WifiPower::apply_() {
  esp_err_t err = esp_wifi_set_max_tx_power(this->choice_.current() == Power::LOW ? LOW_POWER : FULL_POWER);
  if (err != ESP_OK)
    ESP_LOGW(TAG, "Can't set the power: %s", esp_err_to_name(err));
}

void WifiPower::save_(const char *key, uint8_t value) {
  nvs_handle_t settings;
  esp_err_t err = nvs_open(NVS_SETTINGS, NVS_READWRITE, &settings);
  if (err == ESP_OK) {
    err = nvs_set_u8(settings, key, value);
    if (err == ESP_OK)
      err = nvs_commit(settings);
    nvs_close(settings);
  }
  if (err != ESP_OK)
    ESP_LOGW(TAG, "Can't save %s: %s", key, esp_err_to_name(err));
}

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32 && USE_WIFI
