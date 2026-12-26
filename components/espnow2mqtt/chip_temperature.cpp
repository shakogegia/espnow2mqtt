#include "chip_temperature.h"

#ifdef USE_ESP32

#include <cmath>

#include "esphome/core/log.h"

namespace esphome::espnow2mqtt {

#ifdef USE_ESPNOW2MQTT_TEMPERATURE

static const char *const TAG = "espnow2mqtt.temperature";

bool ChipTemperature::setup() {
  // Where it is most exact. The driver changes to another range when the chip gets warmer.
  temperature_sensor_config_t config = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
  temperature_sensor_handle_t sensor = nullptr;
  esp_err_t err = temperature_sensor_install(&config, &sensor);
  if (err == ESP_OK) {
    err = temperature_sensor_enable(sensor);
    if (err != ESP_OK)
      temperature_sensor_uninstall(sensor);
  }
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Can't measure the chip temperature: %s", esp_err_to_name(err));
    return false;
  }
  this->sensor_ = sensor;
  return true;
}

std::optional<int> ChipTemperature::read() const {
  float celsius = 0;
  if (this->sensor_ == nullptr || temperature_sensor_get_celsius(this->sensor_, &celsius) != ESP_OK)
    return std::nullopt;
  return static_cast<int>(std::lround(celsius));
}

#else

bool ChipTemperature::setup() { return false; }
std::optional<int> ChipTemperature::read() const { return std::nullopt; }

#endif  // USE_ESPNOW2MQTT_TEMPERATURE

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
