#include "way_back.h"

#ifdef USE_ESP32

#include <esp_ota_ops.h>

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include "signed_updates.h"

namespace esphome::espnow2mqtt {

static const char *const TAG = "espnow2mqtt.way_back";

// Which of the two app partitions has the old firmware, a u32. A restart in between changes nothing.
static constexpr const char *NVS_WAY_BACK = "way_back";
static constexpr uint32_t OLD_IS_FOR_CABLE = 0x100;

static constexpr uint32_t PATIENCE_MS = 5 * 60 * 1000;
// It can first connect with a Wi-Fi from an earlier time, and then get another one that doesn't work
static constexpr uint32_t SETTLED_MS = 60 * 1000;

static const char *name(bool cable) { return cable ? "USB" : "Wi-Fi"; }

void WayBack::setup(nvs_handle_t settings, bool on_cable) {
  this->settings_ = settings;
  this->on_cable_ = on_cable;
  uint32_t old;
  if (nvs_get_u32(settings, NVS_WAY_BACK, &old) != ESP_OK)
    return;
  if (((old & OLD_IS_FOR_CABLE) != 0) == on_cable) {
    ESP_LOGW(TAG, "The bridge did not get to MQTT over %s, so it uses %s again", name(!on_cable), name(on_cable));
    this->stay();
    return;
  }
  const esp_partition_t *partition = esp_partition_find_first(
      ESP_PARTITION_TYPE_APP, static_cast<esp_partition_subtype_t>(old & ~OLD_IS_FOR_CABLE), nullptr);
  // Not after somebody has installed this firmware in another way
  if (partition == nullptr || partition == esp_ota_get_running_partition()) {
    this->stay();
    return;
  }
  this->old_ = partition;
  this->since_ = millis();
}

void WayBack::loop(bool is_connected) {
  if (this->old_ == nullptr)
    return;
  if (is_connected) {
    if (!this->connected_since_)
      this->connected_since_ = millis();
    if (millis() - *this->connected_since_ < SETTLED_MS)
      return;
    ESP_LOGI(TAG, "The bridge gets to MQTT over %s, so it stays with this firmware", name(this->on_cable_));
    this->stay();
    return;
  }
  this->connected_since_.reset();
  if (millis() - this->since_ < PATIENCE_MS)
    return;
  const esp_err_t err = start_again(this->old_);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "The firmware for %s is gone: %s", name(!this->on_cable_), esp_err_to_name(err));
    this->stay();
    return;
  }
  ESP_LOGW(TAG, "The bridge does not get to MQTT over %s, so it goes back to %s", name(this->on_cable_),
           name(!this->on_cable_));
  App.safe_reboot();
}

std::string WayBack::leave() {
  const uint32_t old = esp_ota_get_running_partition()->subtype | (this->on_cable_ ? OLD_IS_FOR_CABLE : 0);
  esp_err_t err = nvs_set_u32(this->settings_, NVS_WAY_BACK, old);
  if (err == ESP_OK)
    err = nvs_commit(this->settings_);
  if (err == ESP_OK) {
    this->old_ = nullptr;  // the next firmware takes its place
    return "";
  }
  ESP_LOGE(TAG, "Can't save the way back: %s", esp_err_to_name(err));
  return "The bridge can't write to its flash";
}

void WayBack::overwrite_old() {
  // Before the first byte: after a power cut, the bridge must not start what it hasn't checked
  if (this->old_ != nullptr)
    this->stay();
}

void WayBack::stay() {
  this->old_ = nullptr;
  if (nvs_erase_key(this->settings_, NVS_WAY_BACK) == ESP_OK)
    nvs_commit(this->settings_);
}

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
