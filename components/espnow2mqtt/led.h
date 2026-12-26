#pragma once

#ifdef USE_ESP32

#include <nvs.h>

#include <cstdint>
#include <optional>
#include <string>

#include "esphome/core/gpio.h"

#include "color_led.h"
#include "espnow2mqtt/discovery.h"

namespace esphome::espnow2mqtt {

/// What the LED shows instead of its switch. Someone who looks at the board may see nothing else of the bridge.
enum class LedSignal : uint8_t { NONE, PAIRING, NO_MQTT, NO_NETWORK };

/// An LED on the board that Home Assistant can switch. Its pin is in the YAML, or Home Assistant sets it, for firmware
/// that doesn't know its board.
class Led {
 public:
  /// From the YAML
  void set_fixed_pin(GPIOPin *pin) { this->fixed_pin_ = pin; }
  void set_fixed_color_pin(uint8_t pin) { this->fixed_color_pin_ = pin; }
  /// Puts the LED in the state that it had before the restart. It is off on a new bridge.
  void setup(nvs_handle_t flash);
  /// Returns if there is a new state() that the bridge must hear of.
  bool loop(LedSignal signal);

  /// Uses the LED on this pin, or none if it is negative. The LED blinks first, and only then flash gets the pin. So a pin
  /// that the board needs for something else, and that stops the bridge, is forgotten after the restart.
  void set_pin(int32_t number, bool inverted, bool color);
  bool is_done() const { return !this->blinking_since_; }
  /// Why the last set_pin() failed, in words for the user
  const std::string &error() const { return this->error_; }

  void turn(bool on);
  const std::optional<e2m::BridgeLed> &state() const { return this->state_; }
  void dump_config() const;

 private:
  bool is_fixed_() const { return this->fixed_pin_ != nullptr || this->fixed_color_pin_; }
  bool use_(uint32_t pin);
  void drop_(const char *error);
  void release_();
  bool uses_(int32_t number) const;
  void finish_();
  void light_(bool on);

  nvs_handle_t flash_{0};
  GPIOPin *fixed_pin_{nullptr};
  std::optional<uint8_t> fixed_color_pin_;
  InternalGPIOPin own_pin_;  ///< From Home Assistant, unless it is a color LED
  ColorLed color_led_;
  uint32_t number_{0};  ///< Of the pin from Home Assistant, with INVERTED and COLOR
  bool in_use_{false};  ///< That pin is an output
  bool changed_{false};
  bool lit_{false};
  std::optional<uint32_t> blinking_since_;
  std::optional<e2m::BridgeLed> state_;
  std::string error_;
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
