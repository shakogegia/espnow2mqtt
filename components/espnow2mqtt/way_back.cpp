#include "way_back.h"

#ifdef USE_ESP32

#include <esp_ota_ops.h>

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::espnow2mqtt {

static const char *const TAG = "espnow2mqtt.way_back";

// Which of the two app partitions has the firmware for Wi-Fi, a u32. A restart in between changes nothing.
static constexpr const char *NVS_WAY_BACK = "way_back";

static constexpr uint32_t PATIENCE_MS = 5 * 60 * 1000;

void WayBack::setup(nvs_handle_t settings, bool on_cable) {
  this->settings_ = settings;
  uint32_t old;
  if (nvs_get_u32(settings, NVS_WAY_BACK, &old) != ESP_OK)
    return;
  if (!on_cable) {
    ESP_LOGW(TAG, "Home Assistant did not reach the bridge over USB, so it uses Wi-Fi again");
    this->stay();
    return;
  }
  const esp_partition_t *partition =
      esp_partition_find_first(ESP_PARTITION_TYPE_APP, static_cast<esp_partition_subtype_t>(old), nullptr);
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
    ESP_LOGI(TAG, "Home Assistant reaches the bridge over USB, so it stays with this firmware");
    this->stay();
    return;
  }
  if (millis() - this->since_ < PATIENCE_MS)
    return;
  const esp_err_t err = esp_ota_set_boot_partition(this->old_);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "The firmware for Wi-Fi is gone: %s", esp_err_to_name(err));
    this->stay();
    return;
  }
  ESP_LOGW(TAG, "Home Assistant does not reach the bridge over USB, so it goes back to Wi-Fi");
  App.safe_reboot();
}

std::string WayBack::leave() {
  esp_err_t err = nvs_set_u32(this->settings_, NVS_WAY_BACK, esp_ota_get_running_partition()->subtype);
  if (err == ESP_OK)
    err = nvs_commit(this->settings_);
  if (err == ESP_OK)
    return "";
  ESP_LOGE(TAG, "Can't save the way back: %s", esp_err_to_name(err));
  return "The bridge can't write to its flash";
}

void WayBack::stay() {
  this->old_ = nullptr;
  if (nvs_erase_key(this->settings_, NVS_WAY_BACK) == ESP_OK)
    nvs_commit(this->settings_);
}

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
