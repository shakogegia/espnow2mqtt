#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

#include "espnow2mqtt/protocol.h"

namespace e2m {

// The last accepted Seq of one sender. Call accept() only after open()
// verified the tag, so a forged packet cannot move the guard forward.
class ReplayGuard {
 public:
  bool accept(Seq seq) {
    if (last_ && !(*last_ < seq)) return false;
    last_ = seq;
    return true;
  }

  std::optional<Seq> last() const { return last_; }

 private:
  std::optional<Seq> last_;
};

// The Seq of each packet that this node sends. It never wraps, because a
// repeated Seq repeats a nonce. After OutOfCounters only a higher epoch helps.
class SeqCounter {
 public:
  explicit SeqCounter(Seq next) : next_(next) {}

  Result<Seq> next() {
    if (next_.counter == UINT32_MAX) return Error::OutOfCounters;
    Seq seq = next_;
    ++next_.counter;
    return seq;
  }

 private:
  Seq next_;
};

// The share of a sender's packets that never arrived, from the gaps between
// their counters, over about the last 100 packets.
class LossMeter {
 public:
  void add(Seq seq, std::optional<Seq> previous) {
    uint32_t missing = 0;
    if (previous && previous->epoch == seq.epoch) missing = seq.counter - previous->counter - 1;
    missing = std::min(missing, kWindow);
    lost_ += missing;
    sent_ += missing + 1;
    if (sent_ > kWindow) {
      lost_ /= 2;
      sent_ /= 2;
    }
  }

  unsigned percent() const { return sent_ == 0 ? 0 : 100 * lost_ / sent_; }

 private:
  static constexpr uint32_t kWindow = 200;

  uint32_t lost_ = 0;
  uint32_t sent_ = 0;
};

}  // namespace e2m
