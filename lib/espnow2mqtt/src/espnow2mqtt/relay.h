#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "espnow2mqtt/protocol.h"

namespace e2m {

// Decides which frames of others a device on mains power sends on, so that devices
// out of the bridge's range reach it. It can't open them, and changes only the ttl.
class Relay {
 public:
  // from is the radio that sent the frame. direct says if this device reaches the
  // bridge itself. If it doesn't, it hands frames to other relays.
  std::optional<Frame> pass_on(ByteView frame, const Mac& from, const Mac& own, const Mac& bridge,
                               bool direct, uint64_t now_ms);

 private:
  // The tag is different for every packet, and the tries for its copies.
  struct Passed {
    std::array<uint8_t, kTagSize> tag{};
    uint8_t tries = 0;
    std::optional<uint64_t> at;
  };

  bool passed_already(ByteView frame, uint8_t tries, uint64_t now_ms);

  std::array<Passed, 16> passed_;
  size_t oldest_ = 0;
};

}  // namespace e2m
