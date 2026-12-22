#pragma once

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

}  // namespace e2m
