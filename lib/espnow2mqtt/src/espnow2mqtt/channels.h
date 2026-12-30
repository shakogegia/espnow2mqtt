#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "espnow2mqtt/protocol.h"

namespace e2m {

// How busy the Wi-Fi channels are, for a bridge that can choose its own.

// These don't overlap, and every country allows them.
constexpr uint8_t kSeparateChannels[] = {1, 6, 11};

// Not every country allows 12 and 13, so they are only for somebody who chose them.
constexpr uint8_t kMaxChannel = 13;

struct ChannelLoad {
  uint8_t channel = 0;
  uint8_t networks = 0;  // that reach into the channel
  uint16_t busy = 0;     // more for each of them, and for a strong one. 0 for none.
};

// Collects the networks that the radio hears while it goes through the channels.
class ChannelSurvey {
 public:
  // second is where the other half of a network with 40 MHz is: 1 above, -1 below, 0 for none.
  // A network can be heard on several channels, and counts once.
  void add(const Mac& network, uint8_t channel, int rssi, int second = 0);

  ChannelLoad load(uint8_t channel) const;
  // One of kSeparateChannels. The first one if they are the same.
  uint8_t quietest() const;

 private:
  struct Network {
    Mac mac;
    uint8_t channel;
    int8_t second;
    uint8_t strength;
  };
  std::vector<Network> networks_;
};

}  // namespace e2m
