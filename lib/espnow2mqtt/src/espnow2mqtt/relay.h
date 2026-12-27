#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "espnow2mqtt/payloads.h"
#include "espnow2mqtt/protocol.h"

namespace e2m {

// Decides which frames of others a device on mains power sends on, so that devices
// out of the bridge's range reach it. It can't open them, and changes only the ttl. So anyone can
// make up what it learns from them, which must not keep a frame from its receiver.
class Relay {
 public:
  // from is the radio that sent the frame. direct says if this device reaches the
  // bridge itself. If it doesn't, it hands frames to other relays.
  std::optional<Frame> pass_on(ByteView frame, const Mac& from, const Mac& own, const Mac& bridge,
                               bool direct, uint64_t now_ms);

  // Notes the signal of a device that this radio hears itself, not through another relay.
  void hear(const Header& header, const Mac& from, int8_t rssi);

  // The signals that are new since they were last taken, at most max of them.
  std::vector<HeardDevice> take_signals(size_t max);

  // The same for the devices whose packets came here through another relay.
  std::vector<FirstRelay> take_first_relays(size_t max);

 private:
  // The tag is different for every packet, and the tries for its copies.
  struct Passed {
    std::array<uint8_t, kTagSize> tag{};
    uint8_t tries = 0;
    std::optional<uint64_t> at;
  };

  bool passed_already(ByteView frame, uint8_t tries, uint64_t now_ms);

  // The last Fetch of a device that it passed on
  struct Fetched {
    Header header;
    Mac from;  // the device, or another relay
    uint64_t at;
    std::optional<uint64_t> several_at{};  // it also came from another radio
  };

  void note_fetch(const Header& fetch, const Mac& from, uint64_t now_ms);
  const Fetched* asked_for(const Header& block, uint64_t now_ms) const;

  std::array<Passed, 16> passed_;
  size_t oldest_ = 0;
  std::vector<Fetched> fetched_;
  // The ones heard last at the end
  std::vector<HeardDevice> new_signals_;
  std::vector<FirstRelay> new_first_relays_;
};

}  // namespace e2m
