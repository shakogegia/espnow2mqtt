#pragma once

#ifdef USE_ESP32

#include <esp_partition.h>
#include <nvs.h>

#include <cstdint>
#include <string>

namespace esphome::espnow2mqtt {

/// The way back to the firmware for Wi-Fi, for a bridge that has got the one for a USB cable over Wi-Fi. If Home Assistant
/// doesn't reach it over the cable, nobody could reach it any more.
class WayBack {
 public:
  void setup(nvs_handle_t settings, bool on_cable);
  void loop(bool is_connected);

  /// The next firmware is for a cable, and this one is the way back. Returns why it can't, in words for the user, or an
  /// empty text.
  std::string leave();
  /// This firmware stays
  void stay();

 protected:
  nvs_handle_t settings_{0};
  const esp_partition_t *old_{nullptr};  ///< Has the firmware for Wi-Fi, until the bridge is connected
  uint32_t since_{0};
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
