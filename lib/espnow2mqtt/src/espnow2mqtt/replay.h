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

// The share of a device's frames that did not reach the bridge, over about the
// last 100 to 200. It counts the frames on the bridge's channel only: a search
// sends on all channels.
class LossMeter {
 public:
  // For every copy of a packet that arrives, after its tag was verified. A relay hears
  // only broadcasts, which are every second copy, so the others are not lost there.
  void add(Seq seq, uint8_t tries, bool relayed = false) {
    const uint32_t share = relayed ? 2 : 1;
    const uint32_t sends = kKnownChannelSends / share;
    const uint32_t sent_before = std::min(tries / share, sends);
    // The first packet since the bridge listens may have had its earlier tries before that
    uint32_t missing = last_ ? sent_before : 0;
    if (last_ && *last_ == seq) {
      if (tries <= last_tries_) return;  // from a relay, or replayed
      missing -= std::min(last_tries_ / share + 1, sent_before);
    } else if (last_ && last_->epoch == seq.epoch && last_->counter < seq.counter) {
      // Not one copy of these packets arrived
      const uint32_t packets = std::min(seq.counter - last_->counter - 1, kWindow);
      missing += packets * sends;
    }
    last_ = seq;
    last_tries_ = tries;
    if (arrived_ < kEnough) ++arrived_;
    missing = std::min(missing, kWindow);
    lost_ += missing;
    sent_ += missing + 1;
    if (sent_ > kWindow) {
      lost_ /= 2;
      sent_ /= 2;
    }
  }

  // For a packet that says nothing about the usual ones. An update sends thousands, and tries
  // faster ways on purpose, so its losses would hide all others for hours.
  void skip(Seq seq, uint8_t tries) {
    if (!last_) return;  // nothing to go on from
    last_ = seq;
    last_tries_ = tries;
  }

  // The bridge did not listen for a while, so the next gap and tries say nothing.
  void pause() { last_.reset(); }

  unsigned percent() const { return sent_ == 0 ? 0 : 100 * lost_ / sent_; }

  // Before, a single packet that got lost would look like a bad connection.
  bool has_enough() const { return arrived_ == kEnough; }

 private:
  static constexpr uint8_t kEnough = 20;
  static constexpr uint32_t kWindow = 200;

  std::optional<Seq> last_;
  uint8_t last_tries_ = 0;
  uint8_t arrived_ = 0;  // up to kEnough
  uint32_t lost_ = 0;
  uint32_t sent_ = 0;
};

}  // namespace e2m
