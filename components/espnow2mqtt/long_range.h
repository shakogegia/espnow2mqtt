#pragma once

#include "esphome/core/defines.h"

#if defined(USE_ESP32) && defined(USE_ESPNOW2MQTT_LONG_RANGE)

#include <cstdint>

#include "esphome/core/component.h"

namespace esphome::espnow2mqtt {

/// Espressif's Long Range mode, which lets the radio also hear devices that are farther away. It's off until somebody
/// turns it on in Home Assistant. The radio gets it before it joins the Wi-Fi, so a change needs a restart. If the bridge
/// then doesn't get to MQTT, nobody could turn it off again, so it does that itself.
class LongRange final : public Component {
 public:
  /// Reads the setting. Without Wi-Fi, the radio starts later, and start() does the rest.
  void setup() override;
  void loop() override;
  void dump_config() override;
  /// Right after wifi, which starts the radio and its first attempt to join in setup()
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI + 1.0f; }

  /// Once the radio runs. Does nothing if it has the mode already.
  void start();
  /// The bridge is on MQTT, so it can stay
  void works();
  /// For the next start. Returns false if it can't be saved.
  bool save(bool on);

  bool is_on() const { return this->is_on_; }

 protected:
  enum Setting : uint8_t { OFF = 0, ON = 1, ON_TRIAL = 2 };

  bool save_(Setting setting);

  Setting setting_{OFF};
  bool is_on_{false};
  uint32_t since_{0};
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32 && USE_ESPNOW2MQTT_LONG_RANGE
