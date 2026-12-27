#include "cable_power.h"

#ifdef USE_ESP32

#include <esp_wifi.h>

#include "esphome/core/log.h"

namespace esphome::espnow2mqtt {

static const char *const TAG = "espnow2mqtt.power";

static constexpr const char *NVS_POWER = "wifi_power";  // u8, a Power, also in wifi_power.cpp

void CablePower::setup(nvs_handle_t settings) {
  this->settings_ = settings;
  uint8_t power;
  if (nvs_get_u8(settings, NVS_POWER, &power) == ESP_OK && power == static_cast<uint8_t>(Power::LOW))
    this->choice_.set_usual(Power::LOW);
  this->use(this->usual());
}

void CablePower::dump_config() const {
  ESP_LOGCONFIG(TAG, "  Transmit power: %s", this->usual() == Power::LOW ? "low" : "full");
}

void CablePower::use(Power power) {
  if (power == this->radio_)
    return;
  const esp_err_t err = esp_wifi_set_max_tx_power(power == Power::LOW ? LOW_POWER : FULL_POWER);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Can't set the power: %s", esp_err_to_name(err));
    return;
  }
  this->radio_ = power;
}

void CablePower::confirmed(Power power) {
  if (!this->choice_.confirmed(power))
    return;
  if (power == Power::LOW) {
    ESP_LOGW(TAG, "The devices hear this board only at low power, so it uses that. The range is shorter");
  } else {
    ESP_LOGI(TAG, "Back to full power");
  }
  this->save_();
}

void CablePower::changed_channel() {
  if (this->usual() == Power::FULL)
    return;
  this->choice_.set_usual(Power::FULL);
  this->save_();
  this->use(Power::FULL);
}

void CablePower::save_() {
  // Full power here doesn't prove that the board can join a Wi-Fi network with it
  const Power power = this->usual() == Power::LOW ? Power::LOW : Power::UNKNOWN;
  esp_err_t err = nvs_set_u8(this->settings_, NVS_POWER, static_cast<uint8_t>(power));
  if (err == ESP_OK)
    err = nvs_commit(this->settings_);
  if (err != ESP_OK)  // the next start finds it out again
    ESP_LOGW(TAG, "Can't save the power: %s", esp_err_to_name(err));
}

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
