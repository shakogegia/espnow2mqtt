#pragma once

#ifdef USE_ESP32

#include <array>
#include <cstdint>
#include <optional>
#include <string>

#include "esphome/core/component.h"
#include "esphome/core/gpio.h"

#include "espnow2mqtt/discovery.h"

namespace esphome::espnow2mqtt {

/// The switch between the antennas of a board that has more than one. Home Assistant says which pins it needs and at what
/// level, because the firmware doesn't know its board.
class Antenna final : public Component {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  /// Before Wi-Fi, which may not reach the router with the wrong antenna
  float get_setup_priority() const override { return setup_priority::HARDWARE; }

  /// Tries these pins for a minute, and then goes back to those from flash. The same pins again within that minute keep
  /// them. So whoever loses the bridge with them can't keep them, and neither can a bridge that they stop. Returns why it
  /// can't, in words for the user, or an empty text.
  std::string set(const e2m::BridgeAntenna &pins);
  /// The pins in flash
  const e2m::BridgeAntenna &kept() const { return this->kept_; }

 protected:
  static constexpr size_t MAX_PINS = 4;

  bool holds_(uint8_t pin) const;
  void hold_(const e2m::BridgeAntenna &pins);
  bool save_(const e2m::BridgeAntenna &pins);

  e2m::BridgeAntenna kept_;
  e2m::BridgeAntenna held_;  ///< The pins that are outputs now
  std::array<InternalGPIOPin, MAX_PINS> outputs_;
  std::optional<uint32_t> trying_since_;
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
