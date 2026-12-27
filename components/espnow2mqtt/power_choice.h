#pragma once

#include <atomic>
#include <cstdint>

namespace esphome::espnow2mqtt {

enum class Power : uint8_t { UNKNOWN = 0, FULL = 1, LOW = 2 };

// In quarters of a dBm
static constexpr int8_t FULL_POWER = 80;
static constexpr int8_t LOW_POWER = 34;  ///< 8.5 dBm

/// Whether to join the Wi-Fi at full or at low power. Low power costs range, so a board only gets it if it needs it.
class PowerChoice {
 public:
  /// What worked last time
  void set_proven(Power power) {
    this->proven_ = power;
    this->low_ = power == Power::LOW;
    this->failures_ = 0;
  }

  /// The router was there, but did not let us in. Returns true if the next attempt needs the other power.
  bool failed() {
    // A router that starts can also refuse, so what has worked before gets more chances
    const uint8_t chances = this->current() == this->proven_ ? 3 : 1;
    if (++this->failures_ < chances)
      return false;
    this->low_ = !this->low_;
    this->failures_ = 0;
    return true;
  }

  void joined() {
    this->proven_ = this->current();
    this->failures_ = 0;
  }

  /// The attempts at another network, or with a wrong password, say little about the power. Returns true if the power changes.
  bool restart() {
    const bool was_low = this->low_;
    this->set_proven(this->proven_);
    return was_low != this->low_;
  }

  /// Whether this board has joined a Wi-Fi before
  bool proven() const { return this->proven_ != Power::UNKNOWN; }

  Power current() const { return this->low_ ? Power::LOW : Power::FULL; }

 private:
  std::atomic<Power> proven_{Power::UNKNOWN};
  std::atomic<bool> low_{false};
  std::atomic<uint8_t> failures_{0};
};

/// The same for a bridge without Wi-Fi. It only knows which of its answers the radio of a device has confirmed. One that got
/// lost goes out again at once with the other power.
class AnswerPower {
 public:
  void set_usual(Power power) {
    this->usual_ = power;
    this->wins_ = 0;
  }
  Power usual() const { return this->usual_; }

  static Power other(Power power) { return power == Power::LOW ? Power::FULL : Power::LOW; }

  /// The other power counts only right after the usual one failed. Returns true if it's the usual one from now on.
  bool confirmed(Power power) {
    if (power == this->usual_) {
      if (this->wins_ > 0)
        this->wins_--;
      return false;
    }
    if (++this->wins_ < WINS)
      return false;
    this->set_usual(power);
    return true;
  }

 private:
  /// A single one can be luck
  static constexpr uint8_t WINS = 3;

  Power usual_{Power::FULL};
  uint8_t wins_{0};  ///< Of the other power, less those of the usual one
};

}  // namespace esphome::espnow2mqtt
