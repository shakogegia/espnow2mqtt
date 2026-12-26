#include "antenna.h"

#ifdef USE_ESP32

#include <esp_private/esp_gpio_reserve.h>
#include <nvs.h>

#include <algorithm>
#include <vector>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include "board_pins.h"

namespace esphome::espnow2mqtt {

static const char *const TAG = "espnow2mqtt.antenna";

static constexpr const char *NVS_SETTINGS = "espnow2mqtt";
// A blob with a byte for each pin: its number, and HIGH for the level. No blob if there is nothing to switch.
static constexpr const char *NVS_ANTENNA = "antenna";
static constexpr uint8_t HIGH_LEVEL = 0x80;

static constexpr uint32_t TRY_MS = 60 * 1000;

static std::vector<uint8_t> all_pins(const e2m::BridgeAntenna &pins) {
  std::vector<uint8_t> all = pins.low;
  all.insert(all.end(), pins.high.begin(), pins.high.end());
  return all;
}

static std::string list(const std::vector<uint8_t> &pins) {
  std::string text;
  for (const uint8_t pin : pins)
    text += (text.empty() ? "GPIO" : ", GPIO") + std::to_string(pin);
  return text.empty() ? "none" : text;
}

void Antenna::setup() {
  uint8_t blob[MAX_PINS];
  size_t size = sizeof blob;
  nvs_handle_t settings;
  if (nvs_open(NVS_SETTINGS, NVS_READONLY, &settings) != ESP_OK)
    return;
  if (nvs_get_blob(settings, NVS_ANTENNA, blob, &size) != ESP_OK)
    size = 0;
  nvs_close(settings);
  for (size_t i = 0; i < size; i++) {
    const uint8_t pin = blob[i] & ~HIGH_LEVEL;
    if (why_not(pin) == nullptr)
      (blob[i] & HIGH_LEVEL ? this->kept_.high : this->kept_.low).push_back(pin);
  }
  this->hold_(this->kept_);
}

bool Antenna::holds_(uint8_t pin) const {
  const std::vector<uint8_t> held = all_pins(this->held_);
  return std::find(held.begin(), held.end(), pin) != held.end();
}

void Antenna::hold_(const e2m::BridgeAntenna &pins) {
  if (pins == this->held_)
    return;
  const std::vector<uint8_t> before = all_pins(this->held_), now = all_pins(pins);
  for (size_t i = 0; i < before.size(); i++) {
    if (std::find(now.begin(), now.end(), before[i]) != now.end())
      continue;
    this->outputs_[i].pin_mode(gpio::FLAG_NONE);
    esp_gpio_revoke(1ULL << before[i]);  // or why_not() would refuse it from now on
  }
  for (size_t i = 0; i < now.size(); i++) {
    InternalGPIOPin &output = this->outputs_[i];
    output.set_pin(static_cast<gpio_num_t>(now[i]));
    output.set_drive_strength(GPIO_DRIVE_CAP_2);
    output.set_flags(gpio::FLAG_OUTPUT);
    output.setup();
    output.digital_write(i >= pins.low.size());
  }
  this->held_ = pins;
}

std::string Antenna::set(const e2m::BridgeAntenna &pins) {
  std::vector<uint8_t> all = all_pins(pins);
  if (all.size() > MAX_PINS)
    return "The bridge can switch 4 pins at most";
  for (const uint8_t pin : all) {
    if (const char *reason = this->holds_(pin) ? nullptr : why_not(pin))
      return reason;
  }
  std::sort(all.begin(), all.end());
  if (std::adjacent_find(all.begin(), all.end()) != all.end())
    return "A pin can't be low and high at the same time";

  const bool confirmed = this->trying_since_ && pins == this->held_;
  if (!confirmed && pins != this->kept_) {
    ESP_LOGI(TAG, "Trying an antenna, low: %s, high: %s", list(pins.low).c_str(), list(pins.high).c_str());
    this->hold_(pins);
    this->trying_since_ = millis();
    return "";
  }
  this->trying_since_.reset();
  if (pins != this->kept_ && !this->save_(pins)) {
    this->hold_(this->kept_);
    return "The bridge can't write to its flash";
  }
  this->kept_ = pins;
  this->hold_(pins);
  return "";
}

bool Antenna::save_(const e2m::BridgeAntenna &pins) {
  std::vector<uint8_t> blob = pins.low;
  for (const uint8_t pin : pins.high)
    blob.push_back(pin | HIGH_LEVEL);
  nvs_handle_t settings;
  esp_err_t err = nvs_open(NVS_SETTINGS, NVS_READWRITE, &settings);
  if (err == ESP_OK) {
    err = blob.empty() ? nvs_erase_key(settings, NVS_ANTENNA)
                       : nvs_set_blob(settings, NVS_ANTENNA, blob.data(), blob.size());
    if (err == ESP_OK)
      err = nvs_commit(settings);
    nvs_close(settings);
  }
  if (err != ESP_OK)
    ESP_LOGE(TAG, "Can't save the antenna: %s", esp_err_to_name(err));
  return err == ESP_OK;
}

void Antenna::loop() {
  if (!this->trying_since_ || millis() - *this->trying_since_ < TRY_MS)
    return;
  ESP_LOGW(TAG, "Nobody confirmed the antenna, so the bridge goes back to the one before");
  this->trying_since_.reset();
  this->hold_(this->kept_);
}

void Antenna::dump_config() {
  if (this->kept_ != e2m::BridgeAntenna{})
    ESP_LOGCONFIG(TAG, "Antenna, low: %s, high: %s", list(this->kept_.low).c_str(), list(this->kept_.high).c_str());
}

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
