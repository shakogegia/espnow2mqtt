// The bridge's part in sharing a broker with other bridges: it keeps its name to
// itself, and leaves alone the devices that another bridge has paired.

#include <algorithm>
#include <iterator>
#include <utility>

#include "espnow2mqtt/bridge.h"

namespace e2m {
namespace {

constexpr uint32_t kAskAgainMs = 500;
// A bridge whose claim gets no echo works anyway: the user has worse problems then.
constexpr uint32_t kAskMs = 3000;
// The time that another bridge has to answer. Until then, nothing goes to a topic
// that would be its own too.
constexpr uint32_t kSettleMs = 3000;

void append(std::vector<std::string>& to, std::vector<std::string> from) {
  std::move(from.begin(), from.end(), std::back_inserter(to));
}

void retain(Message message, Effects& out) {
  out.publish.push_back(Publish{std::move(message.topic), std::move(message.payload), true, true});
}

void say(std::string topic, std::string text, Effects& out) {
  out.publish.push_back(Publish{std::move(topic), std::move(text), false, true});
}

}  // namespace

size_t Bridge::device_count() const {
  return static_cast<size_t>(std::count_if(devices_.begin(), devices_.end(),
                                           [](const auto& d) { return !d.second.elsewhere; }));
}

// The name

Effects Bridge::on_mqtt_connected(uint64_t now) {
  Effects out;
  link_ = Link::Asking;
  heard_links_.reset();
  heard_choices_ = false;
  out.unsubscribe = std::exchange(asked_states_, {});
  asked_first_ = now;
  listens_since_ = now;
  // The echo of the claim comes after the retained messages of the topics before it
  for (auto& [mac, device] : devices_) {
    device.to_announce = true;
    device.owned = false;
    if (device.presence) {
      device.presence->home.reset();
      device.presence->listens_since = now;
    }
    device.reachable.reset();
    device.old_may_read = true;  // it counts until the broker had the time to send it again
    out.subscribe.push_back(owner_topic(mac));
    out.subscribe.push_back(may_read_topic(mac));
    out.subscribe.push_back(reachable_topic(mac));
  }
  out.subscribe.push_back(own_.topic(kClaimPart));
  ask_for_name(now, out);
  return out;
}

void Bridge::ask_for_name(uint64_t now, Effects& out) {
  asked_last_ = now;
  say(own_.topic(kClaimPart), claim_text({own_.mac, false}), out);
}

void Bridge::on_claim(std::string_view text, uint64_t now, Effects& out) {
  const std::optional<Claim> claim = parse_claim(text);
  if (!claim || link_ == Link::Away || link_ == Link::Taken) return;
  if (claim->bridge == own_.mac) {
    if (link_ == Link::Asking) start_work(now, out);
    // Only now all retained messages are through, so the broker no longer has these lists
    for (const auto& [mac, device] : devices_) {
      if (device.old_may_read) on_may_read(mac, "", now, out);
    }
    return;
  }
  // Whoever has the name keeps it. If both have it or neither, the lower address gets it.
  const bool has_it = link_ == Link::Settled;
  const bool keeps_it = has_it == claim->answer ? own_.mac < claim->bridge : has_it;
  if (keeps_it) {
    say(own_.topic(kClaimPart), claim_text({own_.mac, true}), out);
    return;
  }
  give_up_name(out);
}

void Bridge::give_up_name(Effects& out) {
  const std::string other_name = bridge_name_from(own_.mac);
  if (may_rename_ && own_.name != other_name) {
    out.news.push_back("Another bridge has the name " + own_.name + ", so this one is now " +
                       other_name);
    out.rename = other_name;
    return;
  }
  out.news.push_back("Another bridge on this MQTT server has the name " + own_.name +
                     ". Give this one another name");
  // Its devices still work, but only the other bridge can pair new ones.
  const bool works = link_ != Link::Asking;
  link_ = Link::Taken;
  take_links(out);
  if (!works) return start_work(asked_last_, out);
  permit_join_until_.reset();
  candidate_.reset();
  code_.clear();
  out.unsubscribe.push_back(own_.topic(kPermitJoinPart));
  out.unsubscribe.push_back(own_.topic(kPairingCodePart));
  out.unsubscribe.push_back(own_.topic(kTryLinkPart));
  out.unsubscribe.push_back(own_.topic(kMovePart));
  if (led_) out.unsubscribe.push_back(own_.topic(kLedPart));
  if (long_range_) out.unsubscribe.push_back(own_.topic(kLongRangePart));
}

void Bridge::start_work(uint64_t now, Effects& out) {
  for (const auto& entry : devices_) out.unsubscribe.push_back(reachable_topic(entry.first));
  out.subscribe.push_back(own_.topic(kAvailabilityPart));
  if (link_ != Link::Taken) {
    link_ = Link::Settling;
    works_since_ = now;
    out.subscribe.push_back(own_.topic(kPermitJoinPart));
    out.subscribe.push_back(own_.topic(kPairingCodePart));
    out.subscribe.push_back(own_.topic(kTryLinkPart));
    out.subscribe.push_back(own_.topic(kMovePart));
    if (led_) out.subscribe.push_back(own_.topic(kLedPart));
    if (long_range_) out.subscribe.push_back(own_.topic(kLongRangePart));
  }
  out.subscribe.push_back(own_.topic(kTimePart));
  out.subscribe.push_back(own_.topic(kLinksPart));
  out.subscribe.push_back(own_.topic(kConnectionsPart));
  append(out.subscribe, states_.topics());
  append(out.subscribe, firmware_topics());
  retain(bridge_discovery(own_, led_.has_value(), has_temperature_), out);
}

void Bridge::settle(Effects& out) {
  link_ = Link::Settled;
  start_backup(out);
  settle_links(out);
  // The broker has none, so the last one was removed while the bridge was away
  if (!heard_choices_) choices_.clear();
  publish_status(out);
}

void Bridge::tick_link(uint64_t now, Effects& out) {
  if (link_ == Link::Asking) {
    if (now - asked_first_ >= kAskMs) {
      start_work(now, out);
    } else if (now - asked_last_ >= kAskAgainMs) {
      ask_for_name(now, out);
    }
  } else if (link_ == Link::Settling && now - works_since_ >= kSettleMs) {
    settle(out);
  }
}

// The devices

void Bridge::own_device(const Mac& mac, Device& device, Effects& out) {
  device.owned = true;
  retain({owner_topic(mac), owner_text({own_.mac, epoch_, device.key_mark})}, out);
  come_back(mac, device, out);
  // Without our message, another bridge that once had it could announce it as its own
  device.to_announce = true;
}

void Bridge::come_back(const Mac& mac, Device& device, Effects& out) {
  if (!device.elsewhere) return;
  device.elsewhere = false;
  device.reachable.reset();
  device.to_announce = true;
  if (device.stored) save_device(mac, device, device.stored->encoded, out);
  follow_products(out);
  out.news.push_back(mac_text(mac) + " is back from another bridge");
}

void Bridge::on_owner(const Mac& mac, std::string_view text, Effects& out) {
  auto found = devices_.find(mac);
  if (found == devices_.end()) return;
  Device& device = found->second;
  if (text == kAnnounceAgain) {
    if (!device.owned) return;
    device.to_announce = true;
    const std::optional<Reachable> reachable = std::exchange(device.reachable, std::nullopt);
    if (reachable) tell_reachable(mac, device, *reachable, out);
    return;
  }
  if (text.empty() && device.elsewhere) {
    // The other bridge forgot it. Our key is an old one, and after our next restart we would
    // take the device for ours.
    drop_copy(mac, out);
    return;
  }
  const std::optional<Owner> owner = parse_owner(text);
  if (!owner) {
    device.owned = false;  // the next packet from the device puts it right
    return;
  }
  const bool same_key = owner->key_mark == device.key_mark;
  if (owner->bridge == own_.mac) {
    device.owned = same_key;
    // After a pairing, the retained owner from before comes first, and then ours
    if (same_key) come_back(mac, device, out);
    return;
  }
  if (!same_key) {
    if (device.elsewhere) return;
    // In flash, the copy has no description. So if the other bridge forgets the device while this
    // one is off, nothing here can show it again.
    if (device.stored) save_device(mac, device, {}, out);
    leave_device(mac, device, out);
    return;
  }
  // The other bridge got the key from a backup or from this one. The epoch jumps for both, so
  // the higher one is the bridge that has the device now.
  if (owner->epoch < epoch_ || (owner->epoch == epoch_ && owner->bridge > own_.mac)) {
    own_device(mac, device, out);
    return;
  }
  // Two bridges must never use one key, so this copy goes.
  device_left(mac, device.key, device.replay.last(), out);
  leave_device(mac, device, out);
  drop_copy(mac, out);
}

// Of a device that belongs to another bridge
void Bridge::drop_copy(const Mac& mac, Effects& out) {
  out.unsubscribe.push_back(owner_topic(mac));
  out.unsubscribe.push_back(may_read_topic(mac));
  out.erase.push_back(mac);
  devices_.erase(mac);
  publish_backup(out);
  publish_status(out);
}

// Keeps the key: a packet that it opens proves that the device is still ours.
void Bridge::leave_device(const Mac& mac, Device& device, Effects& out) {
  out.news.push_back(mac_text(mac) + " now belongs to another bridge");
  device.owned = false;
  device.elsewhere = true;
  device.listening = false;
  device.stays_awake = false;
  device.reachable.reset();
  device.nudge.reset();
  device.commands = {};
  save_settings(mac, device, out);
  device.watched.clear();
  drop_recent(mac);
  device.told.reset();
  device.update = {};
  if (download_ && download_->device == mac) end_download(out);
  if (!device.to_announce) {
    out.unsubscribe.push_back(command_filter(mac));
    // Our messages may have replaced those of the other bridge
    say(owner_topic(mac), kAnnounceAgain, out);
  }
  device.to_announce = true;
  follow_products(out);
}

// Of the devices in flash, one that has moved away is the least useful.
void Bridge::make_room(Effects& out) {
  if (devices_.size() < kMaxDevices) return;
  auto moved = std::find_if(devices_.begin(), devices_.end(),
                            [](const auto& entry) { return entry.second.elsewhere; });
  if (moved == devices_.end()) return;
  out.unsubscribe.push_back(owner_topic(moved->first));
  out.unsubscribe.push_back(may_read_topic(moved->first));
  out.erase.push_back(moved->first);
  devices_.erase(moved);
}

}  // namespace e2m
