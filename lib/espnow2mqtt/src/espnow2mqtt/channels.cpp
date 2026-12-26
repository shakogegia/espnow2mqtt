#include "espnow2mqtt/channels.h"

#include <algorithm>
#include <cstdlib>

namespace e2m {
namespace {

// What a radio still hears, in dBm. A network counts by how much louder it is.
constexpr int kSilence = -95;
constexpr int kMaxStrength = 65;

// A channel is as wide as four steps from one channel to the next
constexpr int kWidth = 4;
// The other half of a network with 40 MHz
constexpr int kSecondOffset = 4;

// For the RAM. More say nothing new.
constexpr size_t kMaxNetworks = 64;

}  // namespace

void ChannelSurvey::add(const Mac& network, uint8_t channel, int rssi, int second) {
  const auto strength = static_cast<uint8_t>(std::clamp(rssi - kSilence, 1, kMaxStrength));
  const auto known = std::find_if(networks_.begin(), networks_.end(),
                                  [&](const Network& n) { return n.mac == network; });
  if (known != networks_.end()) {
    known->strength = std::max(known->strength, strength);
  } else if (networks_.size() < kMaxNetworks) {
    networks_.push_back({network, channel, static_cast<int8_t>(std::clamp(second, -1, 1)), strength});
  }
}

ChannelLoad ChannelSurvey::load(uint8_t channel) const {
  ChannelLoad load{channel, 0, 0};
  for (const Network& network : networks_) {
    int distance = std::abs(network.channel - channel);
    if (network.second != 0) {
      const int other = network.channel + network.second * kSecondOffset;
      distance = std::min(distance, std::abs(other - channel));
    }
    if (distance >= kWidth) continue;
    ++load.networks;
    load.busy = static_cast<uint16_t>(load.busy + network.strength * (kWidth - distance));
  }
  return load;
}

uint8_t ChannelSurvey::quietest() const {
  ChannelLoad best = load(kSeparateChannels[0]);
  for (const uint8_t channel : kSeparateChannels) {
    const ChannelLoad other = load(channel);
    if (other.busy < best.busy) best = other;
  }
  return best.channel;
}

}  // namespace e2m
