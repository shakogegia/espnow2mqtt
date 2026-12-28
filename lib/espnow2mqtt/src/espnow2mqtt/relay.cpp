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
constexpr uint8_t kMostToAvoid = 64;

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
  const bool is_long = frame.size() > kMaxFrame;
  const std::optional<Mac> way =
      header->type == PacketType::Block ? way_of(*header, is_long, now) : std::nullopt;
  if (is_long && !way) return std::nullopt;  // not each radio takes one
  if (header->type == PacketType::Fetch) note_fetch(*header, from, now);
  if (passed_already(frame, header->tries, now)) return std::nullopt;
  if (up && from != header->origin) renew(new_first_relays_, {header->origin, from});
  Bytes copy(frame.begin(), frame.end());
  // Anyone can write a high ttl, because it isn't signed.
  set_ttl(copy, static_cast<uint8_t>(std::min(header->ttl, kTtl) - 1));
  // Radios confirm a frame to one address and repeat it if it gets lost, unlike a broadcast.
  // Any other answer has to be one, because only its receiver can tell for whom it is.
  Frame passed{kBroadcast, std::move(copy)};
  if (way) {
    passed.to = *way;
    passed.rate = relay_rate(*header);
  } else if (up && direct) {
    passed.to = bridge;
  }
  // A device hears an answer in the mode that it used itself. If another one took the other mode in
  // between, it asks again.
  if (up) far_ = header->long_range;
  set_long_range(passed, !up && far_);
  return passed;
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

void Relay::note_fetch(const Header& fetch, const Mac& from, uint64_t now) {
  const auto lapsed = [&](const Fetched& f) { return now - f.at >= kFetchLapsesMs; };
  fetched_.erase(std::remove_if(fetched_.begin(), fetched_.end(), lapsed), fetched_.end());
  const bool direct = from == fetch.origin;
  Fetched next{fetch, from, now};
  const auto known = std::find_if(fetched_.begin(), fetched_.end(), [&](const Fetched& f) {
    return f.header.origin == fetch.origin;
  });
  if (known != fetched_.end()) {
    const bool is_same = known->header.seq == fetch.seq;
    const bool is_copy = is_same && known->header.tries == fetch.tries;
    next = *known;
    next.header = fetch;
    next.at = now;
    if (is_copy) {
      // Of several copies, the one of the device itself counts most
      if (known->from != fetch.origin) next.from = from;
    } else {
      next.from = from;
      next.went_direct = false;
      if (is_same && known->went_direct) {
        next.to_avoid = known->next_avoid;
        next.next_avoid = std::min<uint8_t>(2 * known->next_avoid, kMostToAvoid);
      } else if (!is_same) {
        if (next.to_avoid > 0) --next.to_avoid;
        if (known->went_direct) next.next_avoid = std::max<uint8_t>(next.next_avoid / 2, kFirstAvoid);
      }
    }
    if (!direct && known->from != fetch.origin && known->from != from) next.several_at = now;
    fetched_.erase(known);
  }
  (direct ? next.direct_at : next.relayed_at) = now;
  if (fetched_.size() == kMaxFetched) fetched_.erase(fetched_.begin());
  fetched_.push_back(next);
}

// The radio that a Block should go to, or nullopt if it has to be a broadcast. It answers the
// last Fetch of a device. It doesn't name that one, but its header has what the bridge knows of it.
std::optional<Mac> Relay::way_of(const Header& block, bool is_long, uint64_t now) {
  const auto lately = [&](const std::optional<uint64_t>& at) { return at && now - *at < kFetchLapsesMs; };
  Fetched* found = nullptr;
  for (Fetched& f : fetched_) {
    if (now - f.at >= kFetchLapsesMs || f.header.seq.epoch != block.peer_epoch ||
        f.header.peer_epoch != block.seq.epoch || f.header.desc_hash != block.desc_hash) {
      continue;
    }
    if (found) return std::nullopt;
    found = &f;
  }
  if (!found) return std::nullopt;
  const Mac& device = found->header.origin;
  // This radio may hear the device only now and then, and the other relay always
  const bool other_is_better = lately(found->relayed_at) &&
                               (found->from != device || found->to_avoid > 0);
  if (lately(found->direct_at) && (is_long || !other_is_better)) {
    found->went_direct = true;
    return device;
  }
  if (is_long || lately(found->direct_at) || lately(found->several_at)) return std::nullopt;
  return found->from;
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
