#pragma once

#ifdef USE_ESP32

#include <soc/soc_caps.h>
#ifdef SOC_RMT_SUPPORTED
#include <driver/rmt_tx.h>
#endif

#include <cstdint>

namespace esphome::espnow2mqtt {

/// One LED that takes its color as data, such as a WS2812. Many boards have only this kind. It is white or off here,
/// because boards mix up the order of the colors.
class ColorLed {
 public:
  static bool is_supported();
  /// Takes the pin, and turns the LED off. Returns if that worked.
  bool start(int32_t pin);
  void write(bool on);
  /// Gives the pin back, and leaves the LED off.
  void stop();
  bool is_started() const { return this->started_; }

 private:
  bool started_{false};
#ifdef SOC_RMT_SUPPORTED
  rmt_channel_handle_t channel_{nullptr};
  rmt_encoder_handle_t encoder_{nullptr};
#endif
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
