#pragma once

#ifdef USE_ESP32

#include "esphome/core/defines.h"

#ifdef USE_ESPNOW2MQTT_TEMPERATURE
#include <driver/temperature_sensor.h>
#endif

#include <optional>

namespace esphome::espnow2mqtt {

/// The sensor in the chip. __init__.py leaves it out for a chip without a usable one, and if the YAML has a sensor of
/// ESPHome that needs it, because the driver has only one user.
class ChipTemperature {
 public:
  /// Returns if there is a sensor.
  bool setup();
  /// In whole degrees Celsius, because the sensor is not more exact than that
  std::optional<int> read() const;

 private:
#ifdef USE_ESPNOW2MQTT_TEMPERATURE
  temperature_sensor_handle_t sensor_{nullptr};
#endif
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
