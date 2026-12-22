#pragma once

#include <cstdint>
#include <optional>

#include "espnow2mqtt/protocol.h"

namespace e2m {

// The last accepted Seq of one sender. Call accept() only after open()
// verified the tag, so a forged packet cannot move the guard forward.
class ReplayGuard {
 public:
  ReplayGuard() = default;
  explicit ReplayGuard(Seq last) : last_(last) {}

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

}  // namespace e2m
