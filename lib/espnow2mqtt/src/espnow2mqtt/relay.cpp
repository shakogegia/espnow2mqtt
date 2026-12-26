#include "espnow2mqtt/relay.h"

#include <algorithm>

namespace e2m {
namespace {

// Copies through other relays come back within this time. It must be shorter than the
// time between two broadcasts of a device, because the tries stop counting at 15.
constexpr uint32_t kSameFrameMs = 50;

constexpr size_t kMaxNewSignals = 32;

}  // namespace

std::optional<Frame> Relay::pass_on(ByteView frame, const Mac& from, const Mac& own,
                                    const Mac& bridge, bool direct, uint64_t now) {
  const Result<Header> header = peek_header(frame);
  if (!header || header->ttl == 0 || header->origin == own) return std::nullopt;
  const PacketInfo& info = packet_info(header->type);
  // A device has to be near the bridge to pair, and the bridge would measure the relay's signal.
  if (info.framing == Framing::Plain) return std::nullopt;
  const bool up = info.direction == Direction::DeviceToBridge;
  // The bridge answers each relay that it hears, so one that is in its range doesn't
  // need the answers that others send on.
  if (!up && direct && from != bridge) return std::nullopt;
  if (passed_already(frame, header->tries, now)) return std::nullopt;
  Bytes copy(frame.begin(), frame.end());
  // Anyone can write a high ttl, because it isn't signed.
  set_ttl(copy, static_cast<uint8_t>(std::min(header->ttl, kTtl) - 1));
  // Radios confirm a frame to one address and repeat it if it gets lost, unlike a broadcast.
  // The answer has to be one, because only its receiver can tell for whom it is.
  return Frame{up && direct ? bridge : kBroadcast, std::move(copy)};
}

void Relay::hear(const Header& header, const Mac& from, int8_t rssi) {
  const PacketInfo& info = packet_info(header.type);
  if (from != header.origin || info.framing == Framing::Plain ||
      info.direction != Direction::DeviceToBridge) {
    return;
  }
  const auto known = std::find_if(new_signals_.begin(), new_signals_.end(),
                                  [&](const HeardDevice& s) { return s.device == from; });
  if (known != new_signals_.end()) {
    new_signals_.erase(known);
  } else if (new_signals_.size() == kMaxNewSignals) {
    new_signals_.erase(new_signals_.begin());
  }
  new_signals_.push_back({from, rssi});
}

std::vector<HeardDevice> Relay::take_signals(size_t max) {
  const auto end = new_signals_.begin() + std::min(max, new_signals_.size());
  std::vector<HeardDevice> taken(new_signals_.begin(), end);
  new_signals_.erase(new_signals_.begin(), end);
  return taken;
}

bool Relay::passed_already(ByteView frame, uint8_t tries, uint64_t now) {
  Passed next;
  std::copy(frame.end() - kTagSize, frame.end(), next.tag.begin());
  next.tries = tries;
  next.at = now;
  for (const Passed& p : passed_) {
    if (p.at && now - *p.at < kSameFrameMs && p.tries == tries && p.tag == next.tag) return true;
  }
  passed_[oldest_] = next;
  oldest_ = (oldest_ + 1) % passed_.size();
  return false;
}

}  // namespace e2m
