#pragma once

#ifdef USE_ESP32

#include <nvs.h>

#include <optional>

#include "power_choice.h"

namespace esphome::espnow2mqtt {

/// How strongly a bridge on a USB or a network cable sends. On Wi-Fi, WifiPower finds that out when the bridge joins the network.
class CablePower {
 public:
  /// Reads what the board needed before, on Wi-Fi too
  void setup(nvs_handle_t settings);
  void dump_config() const;

  Power usual() const { return this->choice_.usual(); }
  /// For all frames from now on. Not while one is on its way.
  void use(Power power);
  /// A device's radio has confirmed a frame with this power
  void confirmed(Power power);
  /// How much a board garbles can depend on the channel
  void changed_channel();

 private:
  void save_();

  AnswerPower choice_;
  Power radio_{Power::FULL};
  nvs_handle_t settings_{0};
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
