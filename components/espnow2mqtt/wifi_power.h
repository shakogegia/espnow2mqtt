#pragma once

#include "esphome/core/defines.h"

#if defined(USE_ESP32) && defined(USE_WIFI)

#include <esp_event.h>

#include <atomic>
#include <cstdint>

#include "esphome/core/component.h"

#include "power_choice.h"

namespace esphome::espnow2mqtt {

/// Many small boards, above all with an ESP32-C3, have an antenna or a power supply that garbles what they send at full
/// power. They see the router and can't join it. This tries low power when joining fails, and remembers what worked.
/// It runs in the task of the ESP-IDF events, so that the power changes before ESPHome tries again, and in the main loop.
class WifiPower final : public Component {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  /// Right after wifi, which starts its first attempt in setup()
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI + 2.0f; }

 protected:
  static void on_event_(void *self, esp_event_base_t base, int32_t id, void *data);
  void on_disconnected_(uint8_t reason);
  void switch_if_(bool changed);
  void apply_();
  void failed_(uint8_t reason);
  void save_(const char *key, uint8_t value);

  PowerChoice choice_;
  std::atomic<uint32_t> joined_at_{0};  ///< When the router let us in, until we have an address. 0 for not now.
  std::atomic<bool> has_address_{false};
  Power saved_{Power::UNKNOWN};
  /// Why joining failed last, at full and at low power. 0 for not yet.
  std::atomic<uint8_t> reasons_[2]{};
  uint8_t saved_reasons_[2]{};
  bool had_network_{false};
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32 && USE_WIFI
