#include "espnow2mqtt/relay.h"

#include <algorithm>

namespace e2m {
namespace {

// Copies through other relays come back within this time. It must be shorter than the
// time between two broadcasts of a device, because the tries stop counting at 15.
constexpr uint32_t kSameFrameMs = 50;

constexpr size_t kMaxNew = 32;

// A device that updates sends the next Fetch much sooner.
constexpr uint32_t kFetchLapsesMs = 1000;
constexpr size_t kMaxFetched = 4;

// Puts what is newest about a device at the end.
template <typename T>
void renew(std::vector<T>& list, const T& item) {
  const auto known = std::find_if(list.begin(), list.end(),
                                  [&](const T& other) { return other.device == item.device; });
  if (known != list.end()) {
    list.erase(known);
  } else if (list.size() == kMaxNew) {
    list.erase(list.begin());
  }
  list.push_back(item);
}

template <typename T>
std::vector<T> take_first(std::vector<T>& list, size_t max) {
  const auto end = list.begin() + std::min(max, list.size());
  std::vector<T> taken(list.begin(), end);
  list.erase(list.begin(), end);
  return taken;
}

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
  const Fetched* asked = header->type == PacketType::Block ? asked_for(*header, now) : nullptr;
  // Not each radio takes a long one
  if (frame.size() > kMaxFrame && !(asked && asked->from == asked->header.origin)) {
    return std::nullopt;
  }
  if (passed_already(frame, header->tries, now)) return std::nullopt;
  if (up && from != header->origin) renew(new_first_relays_, {header->origin, from});
  if (header->type == PacketType::Fetch) note_fetch(*header, from, now);
  Bytes copy(frame.begin(), frame.end());
  // Anyone can write a high ttl, because it isn't signed.
  set_ttl(copy, static_cast<uint8_t>(std::min(header->ttl, kTtl) - 1));
  // Radios confirm a frame to one address and repeat it if it gets lost, unlike a broadcast.
  // Any other answer has to be one, because only its receiver can tell for whom it is.
  if (asked) return Frame{asked->from, std::move(copy), relay_rate(*header)};
  return Frame{up && direct ? bridge : kBroadcast, std::move(copy)};
}

void Relay::hear(const Header& header, const Mac& from, int8_t rssi) {
  const PacketInfo& info = packet_info(header.type);
  if (from != header.origin || info.framing == Framing::Plain ||
      info.direction != Direction::DeviceToBridge) {
    return;
  }
  renew(new_signals_, {from, rssi});
}

std::vector<HeardDevice> Relay::take_signals(size_t max) { return take_first(new_signals_, max); }

std::vector<FirstRelay> Relay::take_first_relays(size_t max) {
  return take_first(new_first_relays_, max);
}

// The address of the device itself always counts most. A frame that goes there is never wrong.
void Relay::note_fetch(const Header& fetch, const Mac& from, uint64_t now) {
  const auto lapsed = [&](const Fetched& f) { return now - f.at >= kFetchLapsesMs; };
  fetched_.erase(std::remove_if(fetched_.begin(), fetched_.end(), lapsed), fetched_.end());
  Fetched next{fetch, from, now};
  const auto known = std::find_if(fetched_.begin(), fetched_.end(), [&](const Fetched& f) {
    return f.header.origin == fetch.origin;
  });
  if (known != fetched_.end()) {
    if (from != fetch.origin) {
      if (known->from == fetch.origin) return;
      next.several_at = known->from == from ? known->several_at : now;
    }
    fetched_.erase(known);
  }
  if (fetched_.size() == kMaxFetched) fetched_.erase(fetched_.begin());
  fetched_.push_back(next);
}

// The Fetch that a Block answers, or nullptr if that isn't certain. The Block doesn't name the
// device, but its header has what the bridge knows of it.
const Relay::Fetched* Relay::asked_for(const Header& block, uint64_t now) const {
  const Fetched* found = nullptr;
  for (const Fetched& f : fetched_) {
    if (now - f.at >= kFetchLapsesMs || f.header.seq.epoch != block.peer_epoch ||
        f.header.peer_epoch != block.seq.epoch || f.header.desc_hash != block.desc_hash) {
      continue;
    }
    if (found || (f.several_at && now - *f.several_at < kFetchLapsesMs)) return nullptr;
    found = &f;
  }
  return found;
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
