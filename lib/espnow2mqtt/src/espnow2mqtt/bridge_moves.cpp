// How a device moves to another bridge without a new pairing: its bridge gives the key to the
// other one, over the broker and encrypted with the backup key that both have. The device then
// searches for the bridge that answers, as it does after a restore of a backup.

#include "espnow2mqtt/bridge.h"

// An ESP8266 can only be a device.
#ifndef ESP8266

#include <algorithm>
#include <utility>

#include "espnow2mqtt/random.h"

namespace e2m {
namespace {

constexpr uint32_t kSayAgainMs = 1000;
constexpr uint32_t kAskForMs = 5000;    // until the other bridge is ready
constexpr uint32_t kGiveForMs = 6000;   // until it has the device
constexpr uint32_t kExpectForMs = 15000;
// A question within this time is the same one again, and a later one is for another try
constexpr uint32_t kSameQuestionMs = 6000;
static_assert(kAskForMs < kSameQuestionMs);
static_assert(kSameQuestionMs + kRequestLifetimeMs + kGiveForMs <= kExpectForMs);
// Between a new epoch and those of before. They may have grown a little since the other bridge
// heard them, so it is less than the other one adds.
constexpr uint32_t kLeastDistance = 0x80000;
// With the description. A bridge on a USB cable can't get more in one message
constexpr size_t kMaxSettings = 5000;

// A device that finds its new bridge names that one's epoch in the next packet. One that
// still names an old epoch this much later has searched for it in vain.
constexpr uint8_t kTriesBeforeSearch = 4;  // on the channel of its last bridge
constexpr uint32_t kSearchMs = 2 * kRequestLifetimeMs;
constexpr uint32_t kAskBackAgainMs = 10000;
constexpr uint8_t kAsksBack = 3;
constexpr size_t kMaxMoved = 16;

constexpr std::string_view kIfSilent = "if_silent";

void say(const std::string& bridge, std::string text, Effects& out) {
  out.publish.push_back(Publish{BridgeId({}, bridge).topic(kMovePart), std::move(text), false, true});
}

}  // namespace

// The bridge that has the device

// "if_silent" is from a bridge that had the device before and still hears it search.
void Bridge::move(const Mac& mac, const Device& device, std::string_view order, uint64_t now,
                  Effects& out) {
  const std::string to(next_word(order));
  if (order == kIfSilent && device.contact) return;
  // Somebody gives the same order again
  if (move_ && move_->mac == mac && move_->to == to) return;
  std::optional<Error> refusal;
  if (!valid_bridge_name(to) || to == own_.name || (!order.empty() && order != kIfSilent)) {
    refusal = Error::BadValue;
  } else if (!backup_key_) {
    refusal = Error::NoBackupKey;
  } else if (device.elsewhere) {
    refusal = Error::UnknownDevice;
  } else if (link_ != Link::Settled) {
    refusal = Error::Offline;
  } else if (move_ || expects_device(now)) {
    refusal = Error::Busy;  // a move changes the epochs that this bridge has told another one
  } else if (download_ && download_->device == mac) {
    refusal = Error::Updating;
  }
  if (refusal) {
    out.refused = refusal;
    const std::string text = mac_text(mac) + " " + to + " " + error_name(*refusal);
    out.publish.push_back(Publish{own_.topic(kMoveResultPart), text, false, true});
    return;
  }
  move_ = Move{mac, to, now + kAskForMs, now};
  continue_move(now, out);
}

void Bridge::continue_move(uint64_t now, Effects& out) {
  if (!move_) return;
  const auto found = devices_.find(move_->mac);
  if (found == devices_.end() || found->second.elsewhere) {
    move_.reset();  // somebody forgot it, or paired it with another bridge
    return;
  }
  if (now >= move_->until) {
    // If the other bridge has the device after all, its owner message says so when it comes.
    // Its epoch is far above those that this bridge uses until then.
    end_move(error_name(Error::NoAnswer), out);
    return;
  }
  if (now < move_->next || !connected()) return;
  move_->next = now + kSayAgainMs;
  if (!move_->challenge) {
    say(move_->to, "ask " + own_.name + " " + mac_text(move_->mac), out);
    return;
  }
  const Result<std::string> sealed = handover_of(move_->mac, found->second);
  if (!sealed) return end_move(error_name(sealed.error()), out);
  say(move_->to, "give " + own_.name + " " + *sealed, out);
}

Result<std::string> Bridge::handover_of(const Mac& mac, const Device& device) const {
  Handover handover;
  handover.challenge = *move_->challenge;
  handover.epoch = move_->epoch;
  handover.mac = mac;
  handover.key = device.key;
  handover.stays_awake = device.stays_awake;
  if (device.stored) handover.description = device.stored->encoded;
  if (handover.description.size() + device.saved_settings.size() <= kMaxSettings) {
    handover.settings = device.saved_settings;
  }
  return seal_handover(*backup_key_, handover);
}

// Only the first answer counts, or somebody who sends more of them could keep this bridge silent.
void Bridge::on_move_ready(std::string_view text, uint64_t now, Effects& out) {
  const Result<Offer> offer = open_offer(*backup_key_, text);
  if (!offer) return end_move(error_name(offer.error()), out);
  if (offer->mac != move_->mac) return;
  uint32_t random = 0;
  if (!fill_random(reinterpret_cast<uint8_t*>(&random), sizeof random)) {
    return end_move(error_name(Error::CryptoFailed), out);
  }
  const uint32_t highest = std::max(reserved_epoch_, given_epoch_);
  const Result<uint32_t> epoch = epoch_after_handover(highest, *offer, random);
  if (!epoch) return end_move(error_name(epoch.error()), out);
  // So one that listens notices at once that it has to search, and not at its next Hello
  nudge(devices_.at(move_->mac), now, out);
  move_->challenge = offer->challenge;
  move_->epoch = *epoch;
  // In the flash and in the backup before the other bridge has the key. If this one never hears
  // of that, it has to know it for the next move.
  move_->given_before = given_epoch_;
  given_epoch_ = std::max({given_epoch_, *epoch, offer->highest});
  out.given_epoch = given_epoch_;
  publish_backup(out);
  // The device may still repeat a packet that this bridge has used. The other bridge would
  // use it too, and one press would count twice.
  const std::optional<Contact>& contact = devices_.at(move_->mac).contact;
  move_->next = contact ? std::max(now, contact->at + kRequestLifetimeMs) : now;
  move_->until = move_->next + kGiveForMs;
}

void Bridge::end_move(const char* result, Effects& out) {
  const std::string text = mac_text(move_->mac) + " " + move_->to + " " + result;
  out.publish.push_back(Publish{own_.topic(kMoveResultPart), text, false, true});
  out.news.push_back("Move of " + mac_text(move_->mac) + " to " + move_->to + ": " + result);
  move_.reset();
}

// Two bridges must not seal with the same key.
bool Bridge::is_silent_for(const Key& key) const {
  if (!move_ || !move_->challenge) return false;
  const auto device = devices_.find(move_->mac);
  return device != devices_.end() && device->second.key.bytes == key.bytes;
}

// Another bridge has published itself as the owner, with the same key.
void Bridge::device_left(const Mac& mac, const Device& device, uint32_t new_epoch, Effects& out) {
  if (!move_ || move_->mac != mac) return;
  if (!move_->challenge || new_epoch < move_->epoch) {
    // One that took it in an earlier move, and says so only now. The one of this move may have it
    // too, so given_epoch_ stays.
    return end_move(error_name(Error::UnknownDevice), out);
  }
  if (moved_.size() >= kMaxMoved) moved_.erase(moved_.begin());
  moved_.insert_or_assign(mac, Moved{device.key, move_->to, epoch_, device.replay.last()});
  given_epoch_ = move_->given_before;
  out.given_epoch = given_epoch_;
  end_move("moved", out);
}

// If the new bridge is out of its reach, a device goes on to search. It does that on the channel
// of its old bridge first, and that one asks for it back. Returns if the frame was from one that
// moved away.
bool Bridge::hear_moved(const Mac& mac, ByteView frame, uint64_t now, Effects& out) {
  const auto found = moved_.find(mac);
  if (found == moved_.end()) return false;
  Moved& moved = found->second;
  const Result<Packet> packet = open(moved.key, frame);
  if (!packet) return false;
  const Seq& seq = packet->header.seq;
  if (moved.last && !(*moved.last < seq)) return true;  // anybody can repeat an old one
  if (packet->header.peer_epoch > moved.epoch) {
    moved_.erase(found);  // it has an answer of the new bridge
    return true;
  }
  if (!moved.heard) {
    // The end of a search says nothing, because it may have begun before the other bridge had
    // the device
    if (packet->header.tries >= kTriesBeforeSearch) return true;
    moved.heard = seq;
    moved.heard_at = now;
    return true;
  }
  if (!(*moved.heard < seq) || now - moved.heard_at < kSearchMs) return true;
  if (moved.asked > 0 && now - moved.asked_at < kAskBackAgainMs) return true;
  if (moved.asked == kAsksBack) {
    moved_.erase(found);
    return true;
  }
  ++moved.asked;
  moved.asked_at = now;
  out.news.push_back(mac_text(mac) + " doesn't reach " + moved.to + ", so this bridge asks for it");
  out.publish.push_back(Publish{command_topic(mac, kMoveKey),
                                own_.name + " " + std::string(kIfSilent), false, true});
  return true;
}

// What another bridge says

void Bridge::on_move(std::string_view text, uint64_t now, Effects& out) {
  if (link_ != Link::Settled) return;  // the other one says it again
  const std::string_view word = next_word(text);
  const std::string by(next_word(text));
  if (!valid_bridge_name(by) || by == own_.name) return;
  if (word == "give") return on_handover(by, text, now, out);
  const std::optional<Mac> mac = parse_mac(next_word(text));
  if (!mac) return;
  if (word == "ask") return on_move_asked(*mac, by, now, out);
  if (!move_ || move_->mac != *mac || move_->to != by || devices_.count(*mac) == 0) return;
  if (word == "refused") {
    const bool is_name = !text.empty() && std::all_of(text.begin(), text.end(), [](char c) {
      return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    });
    end_move(is_name ? std::string(text).c_str() : "BadValue", out);
  } else if (word == "ready" && !move_->challenge) {
    on_move_ready(text, now, out);
  }
}

// The bridge that gets the device

bool Bridge::expects_device(uint64_t now) const {
  return expected_ && now - expected_->since < kExpectForMs;
}

void Bridge::on_move_asked(const Mac& mac, const std::string& by, uint64_t now, Effects& out) {
  const auto known = devices_.find(mac);
  std::optional<Error> refusal;
  if (!backup_key_) {
    refusal = Error::NoBackupKey;
  } else if (!unreadable_backup_.empty()) {
    refusal = Error::UnreadableBackup;  // or the first device would push out the backup of others
  } else if (known != devices_.end() && !known->second.elsewhere) {
    refusal = Error::AlreadyPaired;
  } else if (move_ || (expects_device(now) && expected_->from != by)) {
    refusal = Error::Busy;
  } else if (device_count() >= kMaxDevices) {
    refusal = Error::TooManyDevices;
  } else if (!has_room_for(kUsualDescription)) {
    refusal = Error::NoMemory;
  }
  const bool same = expected_ && expected_->mac == mac && expected_->from == by &&
                    now - expected_->since < kSameQuestionMs;
  if (!refusal && !same) {
    Expected expected{mac, by, {}, now};
    if (fill_random(expected.challenge.data(), expected.challenge.size())) {
      expected_ = std::move(expected);
    } else {
      refusal = Error::CryptoFailed;
    }
  }
  const std::string start = own_.name + " " + mac_text(mac) + " ";
  if (refusal) return say(by, "refused " + start + error_name(*refusal), out);
  const Result<std::string> offer = seal_offer(
      *backup_key_,
      {expected_->challenge, mac, epoch_, std::max(reserved_epoch_, given_epoch_)});
  if (!offer) return say(by, "refused " + start + error_name(offer.error()), out);
  say(by, "ready " + start + *offer, out);
}

void Bridge::on_handover(const std::string& by, std::string_view text, uint64_t now,
                         Effects& out) {
  if (!expects_device(now) || expected_->from != by || !backup_key_) return;
  const Mac mac = expected_->mac;
  const auto refuse = [&](Error reason) {
    out.refused = reason;
    say(by, "refused " + own_.name + " " + mac_text(mac) + " " + error_name(reason), out);
  };
  const Result<Handover> handover = open_handover(*backup_key_, text);
  if (!handover) return refuse(handover.error());
  // Somebody repeats one that this bridge once got
  if (handover->challenge != expected_->challenge || handover->mac != mac) return;
  expected_.reset();
  const auto known = devices_.find(mac);
  if (known != devices_.end() && !known->second.elsewhere) return refuse(Error::AlreadyPaired);
  if (device_count() >= kMaxDevices) return refuse(Error::TooManyDevices);
  if (!has_room_for(std::max(kUsualDescription, handover->description.size()))) {
    return refuse(Error::NoMemory);
  }
  // It is either the epoch that this bridge has, or far above all that it may use
  const uint32_t highest = std::max(reserved_epoch_, given_epoch_);
  if (handover->epoch > epoch_ &&
      (handover->epoch <= highest || handover->epoch - highest < kLeastDistance)) {
    return refuse(Error::BadValue);
  }
  take_device(*handover, std::max(handover->epoch, epoch_), now, out);
}

void Bridge::take_device(const Handover& handover, uint32_t epoch, uint64_t now, Effects& out) {
  const Mac& mac = handover.mac;
  forgotten_.erase(mac);
  moved_.erase(mac);
  if (devices_.count(mac) == 0) make_room(out);
  if (epoch != epoch_) {
    reserved_epoch_ = epoch + kEpochBlock - 1;
    out.epoch = reserved_epoch_;
    last_epoch_since_.reset();
    epoch_since_ = now;
    epoch_ = epoch;
    seq_ = SeqCounter(Seq{epoch_, 0});
  }
  // Home Assistant says it for every device or for none
  const bool are_told = std::any_of(devices_.begin(), devices_.end(),
                                    [](const auto& entry) { return entry.second.may_read; });
  restore({mac, {handover.key, handover.description}}, handover.settings);
  Device& device = devices_.at(mac);
  device.first_epoch = epoch_;
  device.joined_at = now;
  device.stays_awake = handover.stays_awake;
  if (device.presence) device.presence->listens_since = now;
  if (are_told) device.may_read.emplace();
  save_device(mac, device, device.stored ? device.stored->encoded : Bytes(), out);
  if (!handover.settings.empty()) out.settings.push_back({mac, handover.settings});
  out.subscribe.push_back(owner_topic(mac));
  out.subscribe.push_back(may_read_topic(mac));
  // The old bridge deletes its key when it sees this
  own_device(mac, device, out);
  tell_heard(mac, device, out);
  ask_known_states(out);
  out.news.push_back("Took " + mac_text(mac) + " over from another bridge");
  publish_backup(out);
  publish_status(out);
}

}  // namespace e2m

#endif
