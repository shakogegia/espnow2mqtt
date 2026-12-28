#include "long_range.h"

#if defined(USE_ESP32) && defined(USE_ESPNOW2MQTT_LONG_RANGE)

#include <esp_wifi.h>
#include <nvs.h>

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::espnow2mqtt {

static const char *const TAG = "espnow2mqtt.long_range";

static constexpr const char *NVS_SETTINGS = "espnow2mqtt";
static constexpr const char *NVS_LONG_RANGE = "long_range";

static constexpr uint32_t TRIAL_MS = 5 * 60 * 1000;

static esp_err_t add_mode() {
#if CONFIG_SOC_WIFI_SUPPORT_5G
  // The mode is only on 2.4 GHz, where all of ESP-NOW is
  wifi_protocols_t modes{};
  const esp_err_t err = esp_wifi_get_protocols(WIFI_IF_STA, &modes);
  modes.ghz_2g |= WIFI_PROTOCOL_LR;
  return err == ESP_OK ? esp_wifi_set_protocols(WIFI_IF_STA, &modes) : err;
#else
  uint8_t modes = 0;
  const esp_err_t err = esp_wifi_get_protocol(WIFI_IF_STA, &modes);
  return err == ESP_OK ? esp_wifi_set_protocol(WIFI_IF_STA, modes | WIFI_PROTOCOL_LR) : err;
#endif
}

void LongRange::setup() {
  this->since_ = millis();
  nvs_handle_t settings;
  uint8_t setting = OFF;
  if (nvs_open(NVS_SETTINGS, NVS_READONLY, &settings) == ESP_OK) {
    if (nvs_get_u8(settings, NVS_LONG_RANGE, &setting) == ESP_OK && setting <= ON_TRIAL)
      this->setting_ = static_cast<Setting>(setting);
    nvs_close(settings);
  }
  if (this->setting_ != OFF)
    this->is_on_ = add_mode() == ESP_OK;
}

void LongRange::start() {
  if (this->setting_ == OFF || this->is_on_)
    return;
  const esp_err_t err = add_mode();
  this->is_on_ = err == ESP_OK;
  if (err != ESP_OK)
    ESP_LOGE(TAG, "The radio can't use Long Range mode: %s", esp_err_to_name(err));
}

void LongRange::dump_config() { ESP_LOGCONFIG(TAG, "Long Range mode: %s", ONOFF(this->is_on_)); }

void LongRange::loop() {
  if (this->setting_ != ON_TRIAL || millis() - this->since_ < TRIAL_MS)
    return;
  ESP_LOGE(TAG, "The bridge didn't get to MQTT with Long Range mode, so it turns that off and restarts");
  if (this->save_(OFF))
    App.safe_reboot();
}

void LongRange::works() {
  if (this->setting_ == ON_TRIAL)
    this->save_(ON);
}

bool LongRange::save(bool on) { return this->save_(on ? ON_TRIAL : OFF); }

bool LongRange::save_(Setting setting) {
  this->setting_ = setting;  // Also after an error, or loop() would try it all the time
  nvs_handle_t settings;
  esp_err_t err = nvs_open(NVS_SETTINGS, NVS_READWRITE, &settings);
  if (err == ESP_OK) {
    err = nvs_set_u8(settings, NVS_LONG_RANGE, setting);
    if (err == ESP_OK)
      err = nvs_commit(settings);
    nvs_close(settings);
  }
  if (err != ESP_OK)
    ESP_LOGE(TAG, "Can't save Long Range mode: %s", esp_err_to_name(err));
  return err == ESP_OK;
}

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32 && USE_ESPNOW2MQTT_LONG_RANGE
