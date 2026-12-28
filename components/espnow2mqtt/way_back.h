#pragma once

#ifdef USE_ESP32

#include <esp_partition.h>
#include <nvs.h>

#include <cstdint>
#include <optional>
#include <string>

namespace esphome::espnow2mqtt {

/// The way back to the old firmware, for a bridge that changes from Wi-Fi to a USB cable or the other way round. If it
/// doesn't get to MQTT with the new one, maybe nobody could reach it any more.
class WayBack {
 public:
  void setup(nvs_handle_t settings, bool on_cable);
  void loop(bool is_connected);

  /// The next firmware has the other connection, and this one is the way back. Returns why it can't, in words for the
  /// user, or an empty text.
  std::string leave();
  /// A download overwrites the old firmware. Only for the one that leave() has saved, the way back stays.
  void overwrite_old();
  /// This firmware stays
  void stay();

 protected:
  nvs_handle_t settings_{0};
  bool on_cable_{false};
  const esp_partition_t *old_{nullptr};  ///< Has the old firmware, until the bridge is connected
  uint32_t since_{0};
  std::optional<uint32_t> connected_since_;
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
