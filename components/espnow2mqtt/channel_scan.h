#pragma once

#include "esphome/core/defines.h"

#if defined(USE_ESP32) && defined(USE_ESPNOW2MQTT_OWN_CHANNEL)

#include <esp_event.h>

#include <atomic>
#include <cstdint>
#include <string>

#include "espnow2mqtt/channels.h"

namespace esphome::espnow2mqtt {

/// Listens for the Wi-Fi networks on each channel, for a bridge that isn't on Wi-Fi. Between two channels it returns to
/// the bridge's own one, so that no device loses the bridge.
class ChannelScan {
 public:
  void start();
  /// Also returns from another channel, so it has to stop before the bridge changes its own
  void stop(uint8_t home);

  bool is_running() const { return this->next_ != 0; }
  /// If the radio is on another channel
  bool is_away() const { return this->away_; }
  bool is_done() const { return this->next_ > LAST && !this->away_; }
  /// If it has been back for long enough
  bool is_ready() const;

  /// Goes to the next channel
  void leave();
  /// Goes back once it has heard enough. Returns false as long as it has not.
  bool come_back(uint8_t home);

  const e2m::ChannelSurvey &survey() const { return this->survey_; }
  /// If the radio could listen on any channel
  bool worked() const { return this->worked_; }

 private:
  /// The networks on 12 and 13 reach into channel 11
  static constexpr uint8_t LAST = 13;

  static void on_done(void *arg, esp_event_base_t base, int32_t id, void *data);

  e2m::ChannelSurvey survey_;
  std::atomic<bool> heard_{false};  ///< From the task of the events
  bool listens_{false};             ///< To the event
  uint8_t next_{0};                 ///< 0 while nothing runs
  bool away_{false};
  bool worked_{false};
  uint32_t since_{0};  ///< The last change
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32 && USE_ESPNOW2MQTT_OWN_CHANNEL
