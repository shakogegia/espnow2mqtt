#include "espnow2mqtt/bridge.h"

// An ESP8266 can only be a device. Its compiler lacks what the bridge needs.
#ifndef ESP8266

#include <algorithm>
#include <bitset>
#include <charconv>
#include <iterator>
#include <utility>

#include "espnow2mqtt/attributes.h"
#include "espnow2mqtt/report.h"

namespace e2m {
namespace {

// Of a frame with the data of a firmware. Without them, the device waits for it and asks again.
constexpr uint8_t kRepeats = 2;

constexpr uint32_t kDiagnosticsMs = 60 * 1000;
constexpr uint32_t kFirstRelayLapsesMs = 2 * 60 * 1000;  // a relay says it every 50 seconds
constexpr uint32_t kListeningLapsesMs = 3 * 60 * 1000;
// A device that is always on says Hello at least every 50 seconds. After this long it had
// several tries, and time to find the bridge again on another channel.
constexpr uint32_t kGoneAfterMs = 5 * 60 * 1000;
constexpr uint32_t kDownloadLapsesMs = 10 * 1000;
constexpr uint64_t kCommandLifetimeMs = 60 * 60 * 1000;  // for a device without an expiry time
// For what opens a door, and for a device that listens: it gets a command at once or
// something is wrong.
constexpr uint64_t kPromptCommandLifetimeMs = 60 * 1000;
// What the network, the broker's connection and the queue of the messages may need at once
constexpr size_t kSpareMemory = 28 * 1024;
// How much more than its description a device needs for a moment, measured in a simulation
constexpr size_t kAnnouncingTakes = 8;
constexpr uint32_t kPlaceLapsesMs = 20 * 1000;  // so that it ends when nobody looks any more
// Without an answer after this long, the question counts as lost. Older firmware says at most one
// Hello in a second, so its answer can take that long.
constexpr uint32_t kPlaceAnswerMs = 1500;
// With four questions per second. One from 0.38.0 on says two, so its answer is in time as well.
constexpr uint32_t kFastPlaceAnswerMs = 750;
constexpr uint8_t kPlaceAsks = 10;              // the last ones count
constexpr uint32_t kNudgeGapsMs[] = {1000, 2000};  // after the first and the second nudge

// A packet that can make something happen must be sealed for an epoch that is at most
// this old. A device has kRequestLifetimeMs for a request, so an epoch that is about to
// go out must have that much left.
constexpr uint32_t kRecentEpochMs = 2 * kRequestLifetimeMs;
// The same for all other packets. The limit moves on in two steps.
constexpr uint32_t kOldEpochMs = 60 * 60 * 1000;

// A candidate has this long before another device can take its place.
constexpr uint32_t kCandidateMs = 5000;
// So a code of 6 digits holds against 99,999 of 100,000 attackers while pairing is open.
constexpr uint8_t kMaxCodeAnswers = 10;
constexpr uint32_t kRefusalGapMs = 1000;
// A near device sounds far away on the channels next to the bridge's own. It asks on all
// 13 within 1.6 s, so after this long the bridge has missed it twice on the right one.
constexpr uint32_t kFarAwayMs = 4000;

// How long a dead connection can go unnoticed. ESPHome's keepalive is 15 seconds.
constexpr uint32_t kRecentMs = 45 * 1000;
// A value that expires counts as new when it arrives, so it must not be older.
constexpr uint32_t kLateValueMs = 30 * 1000;

constexpr size_t kMaxTold = 32;  // paths of one device
constexpr size_t kMaxWaitingParts = 2 * kMaxParts;  // for one device

void publish(Message message, bool retained, Effects& out) {
  out.publish.push_back(
      Publish{std::move(message.topic), std::move(message.payload), retained, retained});
}

void publish_all(std::vector<Message> messages, bool retained, Effects& out) {
  for (Message& message : messages) publish(std::move(message), retained, out);
}

bool says_code_support(const Packet& packet, CodeSupport support) {
  return packet.header.type == PacketType::PairReq &&
         packet.header.peer_epoch == static_cast<uint32_t>(support);
}

LastPairing refusal_of(const Mac& mac, Error reason) {
  return {"Refused " + mac_text(mac) + ": " + error_text(reason), "refused", mac_text(mac),
          error_name(reason)};
}

void append(std::vector<std::string>& to, std::vector<std::string> from) {
  std::move(from.begin(), from.end(), std::back_inserter(to));
}

std::vector<std::string> without(std::vector<std::string> topics,
                                 const std::vector<std::string>& removed) {
  topics.erase(std::remove_if(topics.begin(), topics.end(),
                              [&](const std::string& topic) {
                                return std::find(removed.begin(), removed.end(), topic) !=
                                       removed.end();
                              }),
               topics.end());
  return topics;
}

// It is still wanted when the device wakes, however late that is, and nothing
// moves, opens or sounds because of it.
bool is_setting(const Entity& entity) {
  return entity.kind != EntityKind::Button && !comes_in_parts(entity.kind) && !moves(entity.kind) && !acts_now_or_never(entity) &&
         entity.entity_category == "config";
}

// The hash of the description that the entity ids belong to, then the items.
Bytes encode_settings(uint16_t desc_hash, const std::vector<ReportItem>& items) {
  if (items.empty()) return {};
  Writer w(kMaxStoredDescription);  // each item is smaller than its entity's description
  w.u16(desc_hash);
  write_items(w, items);
  Result<Bytes> encoded = std::move(w).finish();
  return encoded ? std::move(*encoded) : Bytes{};
}

// Nothing if they are damaged or belong to another description.
std::vector<ReportItem> decode_settings(ByteView encoded, uint16_t desc_hash) {
  Reader r(encoded);
  if (r.u16() != desc_hash) return {};
  Result<std::vector<ReportItem>> items = read_items(r);
  return items && r.finish() ? std::move(*items) : std::vector<ReportItem>{};
}

// Entity ids in these packets mean what the device's description says.
bool needs_description(PacketType type) {
  return type == PacketType::Report || type == PacketType::Hello || type == PacketType::Picture;
}

}  // namespace

Description Bridge::Stored::decode() const {
  Result<Description> description = decode_description(encoded);
  return description ? std::move(*description) : Description{};
}

Bridge::Incoming::Incoming(const Packet& packet, const Device* device)
    : packet_(&packet),
      stored_(device && device->stored && device->stored->hash == packet.header.desc_hash
                  ? &*device->stored
                  : nullptr) {}

const Description& Bridge::Incoming::description() {
  if (!description_) description_ = stored_ ? stored_->decode() : Description{};
  return *description_;
}

Result<Report>& Bridge::Incoming::report() {
  if (!report_) report_ = decode_report(packet_->payload);
  return *report_;
}

// An old press of a button would still open something, and an old state could too. An
// old measurement can't do much, and a sensor saves battery without another exchange.
bool Bridge::must_be_recent(Incoming& incoming) {
  const PacketType type = incoming.header().type;
  if (type == PacketType::Call) return true;
  // The last piece makes a picture appear, and nobody sees that it is an old one
  if (type == PacketType::Picture) return true;
  // Somebody who comes home can unlock a door
  if (type != PacketType::Describe && find_presence(incoming.description())) return true;
  if (type != PacketType::Report) return false;
  const Result<Report>& report = incoming.report();
  return report && std::any_of(report->items.begin(), report->items.end(),
                               [&](const ReportItem& item) {
                                 const Entity* entity =
                                     find_entity(incoming.description(), item.entity_id);
                                 return entity && entity->kind != EntityKind::Sensor;
                               });
}

void Bridge::restore(const DeviceRecord& record, const Bytes& settings) {
  Device device;
  device.key = record.saved.key;
  device.key_mark = key_mark(device.key);
  const Bytes& encoded = record.saved.description;
  Result<Description> description = decode_description(encoded);
  if (description && check_storable(encoded, *description) && has_room_for(encoded.size())) {
    device.stored = Stored{encoded, description_hash(encoded), description->product};
    follow_silence(device, *description, booted_);
    for (ReportItem& item : decode_settings(settings, device.stored->hash)) {
      const Entity* entity = find_entity(*description, item.entity_id);
      if (entity && is_setting(*entity)) {
        device.commands.push(entity->kind, std::move(item), {std::nullopt});
      }
    }
  }
  // If they are of no use, the first packet of the device removes them
  device.saved_settings = settings;
  devices_.insert_or_assign(record.mac, std::move(device));
}

// Backup

Effects Bridge::enable_backup(const BackupKey& key, bool may_restore) {
  Effects out;
  backup_key_ = key;
  may_restore_ = may_restore && devices_.empty();
  backup_error_.reset();
  unreadable_backup_.clear();
  if (link_ == Link::Settled) {
    start_backup(out);
    publish_status(out);
  }
  return out;
}

void Bridge::start_backup(Effects& out) {
  if (!backup_key_) return;
  if (may_restore_) {
    out.subscribe.push_back(own_.topic(kBackupPart));
  } else {
    publish_backup(out);
  }
}

void Bridge::publish_backup(Effects& out) {
  if (!backup_key_) return;
  if (may_restore_) {
    // From here on, the devices of this bridge are the ones that count.
    may_restore_ = false;
    out.unsubscribe.push_back(own_.topic(kBackupPart));
  }
  // The topic may have the backup of another bridge with this name. settle() makes up for it.
  if (link_ != Link::Settled) return;
  if (!unreadable_backup_.empty()) {
    // It may be the only copy of the keys of many devices, with a wrong backup key here.
    publish({own_.topic(kOldBackupPart), std::move(unreadable_backup_)}, true, out);
    unreadable_backup_.clear();
  }
  Backup backup{own_.mac, std::max(reserved_epoch_, given_epoch_), {}};
  for (const auto& [mac, device] : devices_) backup.devices.push_back({mac, device.key});
  Result<std::string> sealed = seal_backup(*backup_key_, backup);
  backup_error_.reset();
  if (sealed) {
    publish({own_.topic(kBackupPart), std::move(*sealed)}, true, out);
  } else {
    backup_error_ = sealed.error();
  }
}

void Bridge::read_backup(std::string_view text, Effects& out) {
  if (!backup_key_ || !may_restore_ || text.empty()) return;
  Result<Backup> backup = open_backup(*backup_key_, text);
  if (backup && backup->devices.size() > kMaxDevices) backup = Error::TooManyDevices;
  if (!backup) {
    backup_error_ = backup.error();
    unreadable_backup_ = text;
    out.news.push_back("Can't restore the backup on the broker: " + backup_text());
    publish_status(out);
    return;
  }
  backup_error_.reset();
  unreadable_backup_.clear();
  if (backup->devices.empty()) return;
  // Home Assistant would keep the old bridge as a second one that is offline.
  if (backup->bridge != own_.mac) publish({bridge_discovery_topic(backup->bridge), ""}, true, out);
  out.restore = std::move(*backup);
}

// Frames

Effects Bridge::receive(ByteView frame, const RadioInfo& radio, uint64_t now) {
  Effects out;
  if (Result<void> used = handle(frame, radio, now, out); !used) out.refused = used.error();
  if (const Result<Header> header = peek_header(frame); header) {
    // In the mode of this very frame, because the device may just look which one works
    for (Frame& answer : out.send) {
      if (answer.to == radio.source) set_long_range(answer, header->long_range);
    }
  }
  if (!connected()) {
    // The next connect makes up for it
    out.publish.clear();
    out.subscribe.clear();
    out.clear.clear();
    out.unsubscribe.clear();
  }
  return out;
}

Result<void> Bridge::handle(ByteView frame, const RadioInfo& radio, uint64_t now, Effects& out) {
  Result<Header> peeked = peek_header(frame);
  if (!peeked) {
    if (is_other_pair_req(frame) && connected() && permit_join_until_ &&
        radio.rssi >= kMinPairingRssi) {
      refuse_pairing(radio.source, peeked.error(), now, out);
    }
    return peeked.error();
  }
  if (packet_info(peeked->type).direction != Direction::DeviceToBridge) {
    return Error::WrongDirection;
  }
  const bool offline = !connected();
  const bool wants_to_pair =
      peeked->type == PacketType::PairReq || peeked->type == PacketType::CodePairReq;
  if (offline && (wants_to_pair || devices_.count(peeked->origin) == 0)) {
    return Error::Offline;
  }
  if (now - booted_ < kRequestLifetimeMs) return Error::JustBooted;
  if (wants_to_pair) {
    Result<Packet> packet = open_plain(frame);
    return packet ? pair(*packet, radio, now, out) : packet.error();
  }

  const Mac mac = peeked->origin;
  auto found = devices_.find(mac);
  Device* device = found == devices_.end() ? nullptr : &found->second;
  Result<Packet> packet = device ? open(device->key, frame) : Error::UnknownDevice;
  const bool from_candidate = !packet && !offline && candidate_ && candidate_->mac == mac;
  if (from_candidate) packet = open(candidate_->key, frame);
  if (!packet) {
    const Error reason = packet.error();
    if (hear_moved(mac, frame, now, out)) return Error::UnknownDevice;
    auto forgotten = forgotten_.find(mac);
    if (forgotten == forgotten_.end()) return reason;
    packet = open(forgotten->second, frame);
    if (!packet) return reason;
    Ack ack;
    ack.in_reply_to = packet->header.seq.counter;
    ack.forgotten = true;
    Result<void> sent = send(PacketType::Ack, forgotten->second, packet->header.seq.epoch, 0,
                             encode(ack), radio.source, out);
    return sent ? Error::UnknownDevice : sent;
  }
  // What this bridge used now, the next one would get once more
  if (!from_candidate && is_silent_for(device->key)) return Error::Busy;
  const Header& header = packet->header;
  Incoming incoming(*packet, device);
  if (offline && !works_offline(*device, incoming)) {
    // The bridge may have used an earlier copy, whose message is stuck
    if (device->replay.last() == header.seq || !can_wait(*device, incoming)) return Error::Offline;
    return put_off(device->key, header, radio, out);
  }

  const uint32_t oldest = std::max(oldest_epoch_, device && !from_candidate ? device->first_epoch : 0);
  if (header.peer_epoch < oldest || header.peer_epoch > epoch_) {
    return ask_again(from_candidate ? candidate_->key : device->key, header, radio, now, out);
  }
  if (from_candidate) {
    if (header.type != PacketType::Describe) return Error::Unsupported;
    device = &admit(mac, out);
    incoming = Incoming(*packet, device);  // nothing has read the old device's description
  }

  const std::optional<Seq> last = device->replay.last();
  // An old packet, which anyone can send again, says nothing about the device as it is now:
  // not that its radio is in range, and not how many of its packets get lost.
  if (last && header.seq < *last) return Error::Replayed;
  if (last && header.seq.epoch > last->epoch) {
    device->commands.device_restarted();
    device->is_relay = false;  // a switch can turn that off, and the device restarts then
  }
  drop_expired(*device, now);
  if (radio.source == mac) device->heard_at = now;
  if (const auto sender = devices_.find(radio.source); sender != devices_.end()) {
    sender->second.long_range = header.long_range;
    if (sender->first != mac) note_relay(sender->second);
  }
  if (header.type == PacketType::Fetch) {
    device->loss.skip(header.seq, header.tries);
  } else if (!offline) {
    device->loss.add(header.seq, header.tries, radio.source != mac);
  }
  // A device resends its last packet when the answer was lost.
  if (last == header.seq) {
    if (device->refused) return *device->refused;
    note_chosen_way(*device, header, radio, now, out);
    if (!should_answer(*device, header, radio, now)) return {};
    const std::optional<Mac> path = path_of_copy(*device, header, radio, now);
    return path ? answer(*device, *packet, *path, now, out) : Result<void>();
  }
  if (!is_recent(header.peer_epoch, now) &&
      (device->elsewhere ||  // else it would take the device back from the other bridge
       must_be_recent(incoming) ||
       (incoming.is_described() && changes_a_link(*device, incoming)))) {
    return ask_again(device->key, header, radio, now, out);
  }
  if (!device->replay.accept(header.seq)) return Error::Replayed;
  accept(mac, *device, header, radio, now, out);
  device->refused.reset();
  Result<void> used = use(*device, incoming, now, out);
  save_settings(mac, *device, out);
  if (!used) {
    device->refused = used.error();
    return used;
  }
  if (!should_answer(*device, header, radio, now)) return {};
  return answer(*device, *packet, path_of(*device, *packet, radio, now), now, out);
}

// The bridge did not use the packet. The device seals its content again, and with that
// it proves that it still wants it.
Result<void> Bridge::ask_again(const Key& key, const Header& header, const RadioInfo& radio,
                               uint64_t now, Effects& out) {
  if (now - epoch_since_ >= kRecentEpochMs - kRequestLifetimeMs) raise_epoch(now, out);
  const Result<void> sent = send_resync(key, header, radio, out);
  return sent ? Error::OtherEpoch : sent;
}

// Without MQTT, the bridge can't use the packet. Without an answer, the device would search
// all channels for the bridge, and lose the events of that time. With this one, it gives up
// after a few tries, stays on the channel, and tries again later.
Result<void> Bridge::put_off(const Key& key, const Header& header, const RadioInfo& radio,
                             Effects& out) {
  const Result<void> sent = send_resync(key, header, radio, out);
  return sent ? Error::Offline : sent;
}

Result<void> Bridge::send_resync(const Key& key, const Header& header, const RadioInfo& radio,
                                 Effects& out) {
  Ack ack;
  ack.in_reply_to = header.seq.counter;
  ack.resync = true;
  ack.wants_signals = true;
  ack.takes_extras = true;
  return send(PacketType::Ack, key, header.seq.epoch, 0, encode(ack), radio.source, out);
}

bool Bridge::is_recent(uint32_t epoch, uint64_t now) const {
  if (epoch == epoch_) return now - epoch_since_ <= kRecentEpochMs;
  return last_epoch_since_ && epoch + 1 == epoch_ && now - *last_epoch_since_ <= kRecentEpochMs;
}

void Bridge::raise_epoch(uint64_t now, Effects& out) {
  if (epoch_ == reserved_epoch_) {
    if (reserved_epoch_ > UINT32_MAX - kEpochBlock) return;
    reserved_epoch_ += kEpochBlock;
    out.epoch = reserved_epoch_;
    // Whoever restores the backup must start above it. A bridge that still looks for a
    // backup has nothing to save.
    if (!may_restore_) publish_backup(out);
  }
  last_epoch_since_ = epoch_since_;
  epoch_since_ = now;
  seq_ = SeqCounter(Seq{++epoch_, 0});
}

void Bridge::drop_old_epochs(uint64_t now, Effects& out) {
  if (now - half_since_ < kOldEpochMs / 2) return;
  oldest_epoch_ = half_epoch_;
  raise_epoch(now, out);
  half_epoch_ = epoch_;
  half_since_ = now;
}

void Bridge::accept(const Mac& mac, Device& device, const Header& header, const RadioInfo& radio,
                    uint64_t now, Effects& out) {
  device.contact = Contact{radio.source, radio.rssi, header.seq.epoch, now};
  if (header.type == PacketType::Hello) {
    device.nudge.reset();
  } else if (now - device.listened_at > kListeningLapsesMs) {
    // It got a firmware that sleeps, and one without controls never says Hello
    device.listening = false;
    device.stays_awake = false;
  }
  if (header.type != PacketType::Describe) device.has_its_key = true;
  if (!connected()) return;
  // It has only one key, so nobody has paired it since
  const bool announced = !device.to_announce;
  if (!device.owned) own_device(mac, device, out);
  if (!device.stored) return;
  // A Hello says first if the device is always on
  if (header.type != PacketType::Hello) tell_heard(mac, device, out);
  judge_update(mac, device, header, out);
  // If it was announced before, the answer to this packet goes first
  if (device.to_announce && !announced) announce(mac, device, now, out);
  // A packet with another description can be an old one
  const bool is_as_stored =
      header.type != PacketType::Describe && header.desc_hash == device.stored->hash;
  if (device.presence && is_as_stored) tell_presence(mac, device, true, out);
  // It got its old firmware back
  const bool shows_again = is_as_stored && device.cant_show;
  if (shows_again) device.cant_show.reset();
  const bool has_start = device.start_to_tell != StartReason::None;
  if (has_start || shows_again || !device.diagnostics_at ||
      now - *device.diagnostics_at >= kDiagnosticsMs) {
    publish_diagnostics(header, device, now, out);
  }
  const std::optional<Mac> chosen = chosen_radio(mac, device, now);
  if (!chosen || *chosen == radio.source) hear_in_place(header, device, now, out);
}

// Home Assistant learns it with this Hello or the next packet, and not up to a minute later
void Bridge::note_relay(Device& device) {
  if (device.is_relay) return;
  device.is_relay = true;
  device.diagnostics_at.reset();
}

void Bridge::publish_diagnostics(const Header& header, Device& device, uint64_t now,
                                 Effects& out) {
  device.diagnostics_at = now;
  // The device says it once, so only this message has it
  const StartReason start = std::exchange(device.start_to_tell, StartReason::None);
  publish(diagnostics(header, device, now, start), false, out);
}

Message Bridge::diagnostics(const Header& header, const Device& device, uint64_t now,
                            StartReason start) const {
  std::optional<unsigned> loss;
  if (device.loss.has_enough()) loss = device.loss.percent();
  Route way = route(header, device.contact->source);
  if (const std::optional<TwoRelays>& two = device.two_relays;
      two && way.relays == 2 && way.relay == two->last && now - two->at <= kFirstRelayLapsesMs) {
    way.first_relay = two->first;
  }
  way.is_relay = device.is_relay;
  way.long_range = !way.relay && device.long_range;
  way.choice_failed = choice_failed(header.origin, now);
  // The last of two relays can hear the device too, but the packet didn't come that way
  const std::optional<Mac>& hears_it = way.relays == 2 ? way.first_relay : way.relay;
  for (const RelaySignal& signal : device.relay_signals) {
    if (hears_it == signal.relay) way.relay_rssi = signal.rssi;
  }
  return diagnostics_message(header.origin, device.contact->rssi, loss, way, device.listening,
                             device.wakes ? device.wakes->usual : Wake{}, start, device.cant_show);
}

// A place for a device

// Home Assistant says it again and again while somebody looks at the signal. The answer tells it
// that this bridge can do it, long before a device that sleeps says something.
Result<void> Bridge::find_place(const Mac& mac, Device& device, std::string_view order,
                                uint64_t now, Effects& out) {
  const std::string_view speed = next_word(order);
  if (speed != "ON" && speed != "SLOW" && speed != "FAST") return Error::BadValue;
  PlaceWay way;
  if (!order.empty()) {
    way.is_chosen = true;
    if (order == "direct") {
      way.radio = mac;
    } else if (order != "auto") {
      way.radio = parse_mac(order);
      if (!way.radio || *way.radio == mac || devices_.count(*way.radio) == 0) {
        return Error::BadValue;
      }
    }
  }
  // The answers to the questions before say nothing about another way
  if (!device.place || !(device.place->way == way)) device.place = Place{};
  device.place->way = way;
  device.place->until = now + kPlaceLapsesMs;
  device.place->per_second = speed == "SLOW" ? 1 : speed == "FAST" ? kPlaceFastest : 2;
  tell_place(mac, *device.place, std::nullopt, out);
  return {};
}

// The device sent something, and it came the way that counts
void Bridge::hear_in_place(const Header& header, Device& device, uint64_t now, Effects& out) {
  if (!device.place) return;
  if (header.type == PacketType::Hello && device.place->asked > 0) device.place->answers |= 1;
  tell_place(header.origin, *device.place, diagnostics(header, device, now), out);
}

// One that sleeps says something only when it wakes, such as after a press of its button.
void Bridge::ask_from_place(const Mac& mac, Device& device, uint64_t now, Effects& out) {
  Place& place = *device.place;
  if (now >= place.until) {
    device.place.reset();
    return;
  }
  if (!device.listening) return;
  // So a device gets the next question only when it can answer it, however old its firmware is
  const bool answered = place.answers & 1;
  const uint32_t patience =
      place.per_second == kPlaceFastest ? kFastPlaceAnswerMs : kPlaceAnswerMs;
  const uint32_t gap = answered ? 1000 / place.per_second : patience;
  if (place.asked_at && now - *place.asked_at < gap) return;
  place.asked_at = now;
  if (!nudge(device, now, out)) return;
  const Mac last = device.contact->source;
  if (place.asked > 0 && !answered) {
    // The way of its last packet may be one that doesn't work any more
    const Mac way = place.way.radio.value_or(mac);
    if (last != mac) nudge(device, mac, now, out);
    if (way != last && way != mac) nudge(device, way, now, out);
  }
  place.answers = static_cast<uint16_t>(place.answers << 1 & ((1 << kPlaceAsks) - 1));
  place.asked = std::min<uint8_t>(place.asked + 1, kPlaceAsks);
  // A relay says in its Hello how well it hears the device, and the last of two which one is first
  const Mac first = device.two_relays ? device.two_relays->first : last;
  for (const auto& [radio, relay] : devices_) {
    if (&relay != &device && (radio == last || radio == first)) nudge(relay, now, out);
  }
}

void Bridge::tell_place(const Mac& mac, const Place& place, const std::optional<Message>& heard,
                        Effects& out) {
  const size_t answers = std::bitset<kPlaceAsks>(place.answers).count();
  publish(place_message(mac, heard, place.asked, answers, place.per_second,
                        place.way.is_chosen, place.way.radio),
          false, out);
}

// The device says totals since it got power. What changed since the last time tells what it
// does now.
void Bridge::use_wakes(Device& device, const Wakes& total, uint64_t now) {
  const std::optional<ToldWakes> last = device.wakes;
  const bool goes_on = last && total.count > last->total.count;
  const uint32_t wakes = total.count - (goes_on ? last->total.count : 0);
  if (wakes == 0) return;
  const uint32_t awake_ms = total.awake_ms - (goes_on ? last->total.awake_ms : 0);
  device.wakes = ToldWakes{total, now, {awake_ms / wakes, std::nullopt, total}};
  if (goes_on) {
    device.wakes->usual.every_s = static_cast<uint32_t>((now - last->at) / wakes / 1000);
  }
}

Route Bridge::route(const Header& header, const Mac& source) const {
  if (source == header.origin) return {};
  const auto relay = devices_.find(source);
  const bool described = relay != devices_.end() && relay->second.stored;
  const std::string name = described ? relay->second.stored->decode().name : "";
  // Each of them lowers the ttl
  const unsigned relays = header.ttl < kTtl ? kTtl - header.ttl : 1;
  return {name.empty() ? mac_text(source) : name, source, std::nullopt, std::nullopt, relays};
}

Result<void> Bridge::use(Device& device, Incoming& incoming, uint64_t now, Effects& out) {
  const Packet& packet = incoming.packet();
  const Header& header = packet.header;
  if (needs_description(header.type) && !incoming.is_described()) {
    return {};  // answer() asks for the description
  }
  switch (header.type) {
    case PacketType::Describe:
      return describe(device, packet, now, out);
    case PacketType::Fetch:
      return use_fetch(device, packet, now, out);
    case PacketType::Report: {
      Result<Report>& report = incoming.report();
      if (!report) return report.error();
      join_parts(device, *report);
      const Description& description = incoming.description();
      Result<std::vector<Message>> messages =
          report_messages(header.origin, description, *report);
      if (!messages) return messages.error();
      for (Message& m : *messages) {
        if (m.is_value) remember(header.origin, m, now);
        out.publish.push_back(Publish{std::move(m.topic), std::move(m.payload), m.retain, false});
      }
      follow_links(header.origin, device, description, *report, now, out);
      return {};
    }
    case PacketType::Hello: {
      Result<Hello> hello = decode_hello(packet.payload);
      if (!hello) return hello.error();
      device.said_hello = true;
      device.listening = hello->listening;
      device.stays_awake = hello->listening;
      tell_heard(header.origin, device, out);
      device.listened_at = now;
      device.watched = std::move(hello->paths);
      device.passes_long_frames = hello->passes_long_frames;
      if (hello->is_relay || hello->passes_long_frames) note_relay(device);
      if (hello->listening) device.wakes.reset();
      if (hello->wakes) use_wakes(device, *hello->wakes, now);
      if (hello->start != StartReason::None) device.start_to_tell = hello->start;
      // The next packet can be hours away. Without MQTT, the start waits for a packet with it.
      const bool has_start = device.start_to_tell != StartReason::None;
      const bool has_news = hello->wakes || has_start || !device.diagnostics_at;
      if (has_news && connected()) publish_diagnostics(header, device, now, out);
      for (const LogLine& line : hello->lines) publish(log_message(header.origin, line), false, out);
      tell_watched(header, device, out);
      if (hello->confirm) device.commands.confirm(*hello->confirm);
      for (const HeardDevice& signal : hello->signals) {
        const auto heard = devices_.find(signal.device);
        if (heard == devices_.end()) continue;
        auto& [newest, other] = heard->second.relay_signals;
        if (newest.relay != header.origin) other = newest;
        newest = {header.origin, signal.rssi};
      }
      for (const FirstRelay& first : hello->first_relays) {
        const auto far = devices_.find(first.device);
        // No frame is authenticated for a relay, so it can name a radio that isn't one
        const auto relay = devices_.find(first.relay);
        if (far == devices_.end() || relay == devices_.end()) continue;
        note_relay(relay->second);
        far->second.two_relays = {header.origin, first.relay, now};
      }
      return {};
    }
    case PacketType::Call: {
      Result<Call> call = decode_call(packet.payload);
      if (!call) return call.error();
      publish(call_message(header.origin, *call), false, out);
      return {};
    }
    case PacketType::Picture: {
      Result<Piece> piece = decode_piece(packet.payload);
      if (!piece) return piece.error();
      Result<Message> message = picture_message(header.origin, incoming.description(), *piece);
      if (!message) return message.error();
      publish(std::move(*message), false, out);
      return {};
    }
    default:
      return Error::Unsupported;
  }
}

// Leaves the last part of a content as the whole of it, and none of the others.
void Bridge::join_parts(Device& device, Report& report) {
  for (auto item = report.items.begin(); item != report.items.end();) {
    if (const Part* part = std::get_if<Part>(&item->value)) {
      std::optional<Part> whole = device.parts.add(item->entity_id, *part);
      if (!whole) {
        item = report.items.erase(item);
        continue;
      }
      item->value = std::move(*whole);
    }
    ++item;
  }
}

Result<void> Bridge::describe(Device& device, const Packet& packet, uint64_t now, Effects& out) {
  Result<std::optional<Bytes>> assembled =
      device.assembler.add(packet.header.desc_hash, packet.payload);
  if (!assembled) {
    if (assembled.error() == Error::TooLarge) {
      say_what_shows(device, packet.header, assembled.error(), now, out);
    }
    return assembled.error();
  }
  if (!*assembled) return {};
  Bytes& encoded = **assembled;
  const Mac& mac = packet.header.origin;

  Result<Description> description = decode_description(encoded);
  Result<void> storable =
      description ? check_storable(encoded, *description) : Result<void>(description.error());
  const bool grows = !device.stored || encoded.size() > device.stored->encoded.size();
  if (storable && grows && !has_room_for(encoded.size())) {
    storable = Error::NoMemory;
  }
  const bool just_paired = device.newly_paired;
  say_what_shows(device, packet.header, storable, now, out);
  if (just_paired) {
    device.newly_paired = false;
    const std::string name = " (" + mac_text(mac) + ")";
    if (storable) {
      set_last_pairing({"Paired " + description->name + name, "paired", mac_text(mac)}, out);
    } else {
      set_last_pairing(
          {"Paired, but can't show its entities" + name + ": " +
               description_problem(storable.error()),
           "paired", mac_text(mac), error_name(storable.error())},
          out);
    }
    publish_status(out);
  }
  if (!storable) return storable;

  Description previous;
  std::vector<std::string> old_topics;
  if (device.stored) previous = device.stored->decode();
  if (!device.to_announce) old_topics = command_topics(mac, previous);
  const std::vector<std::string> topics = command_topics(mac, *description);
  append(out.unsubscribe, without(old_topics, topics));
  if (!without(topics, old_topics).empty()) {
    if (!device.to_announce) out.unsubscribe.push_back(command_filter(mac));
    // All of them, because the broker repeats what is retained for the old ones, too
    append(out.clear, topics);
    out.subscribe.push_back(command_filter(mac));
  }
  tell_heard(mac, device, out);
  publish_all(device_discovery(mac, own_, *description, device.stored ? &previous : nullptr), true,
              out);
  publish_all(state_removals(mac, previous, &*description), true, out);
  device.to_announce = false;
  const bool same = device.stored && device.stored->encoded == encoded;
  if (!same || just_paired) follow_silence(device, *description, now);
  if (just_paired && device.presence) tell_presence(mac, device, true, out);
  if (same) return {};

  drop_recent(mac);
  device.commands.keep_same_controls(previous, *description);
  device.known.clear();
  device.known_before.clear();
  device.values.clear();
  restart_links(mac, now, out);
  encoded.shrink_to_fit();  // it stays in RAM, and it grew piece by piece
  device.stored = Stored{std::move(encoded), packet.header.desc_hash, description->product};
  save_device(mac, device, device.stored->encoded, out);
  if (description->build >= device.update.target) device.update = {};
  follow_products(out);
  publish_update(mac, device, out);
  ask_known_states(out);
  return {};
}

// Whether the memory is enough to take a description, and later for the discovery message of
// each device.
bool Bridge::has_room_for(size_t description) const {
  if (!free_memory_) return true;
  size_t largest = description;
  for (const auto& [mac, device] : devices_) {
    if (device.stored) largest = std::max(largest, device.stored->encoded.size());
  }
  return free_memory_() >= kSpareMemory + kAnnouncingTakes * largest;
}

// With a description that the bridge refuses, Home Assistant goes on with the old entities, and
// they get no values. So the diagnostics say why.
void Bridge::say_what_shows(Device& device, const Header& header, const Result<void>& described,
                            uint64_t now, Effects& out) {
  std::optional<Error> cant_show;
  if (!described) cant_show = described.error();
  if (device.cant_show == cant_show) return;
  device.cant_show = cant_show;
  if (device.stored && connected()) publish_diagnostics(header, device, now, out);
}

void Bridge::save_device(const Mac& mac, const Device& device, Bytes description, Effects& out) {
  out.save.push_back(DeviceRecord{mac, SavedDevice{device.key, std::move(description)}});
}

Result<void> Bridge::answer(Device& device, const Packet& packet, const Mac& to, uint64_t now,
                            Effects& out) {
  const Header& header = packet.header;
  const uint16_t desc_hash = device.stored ? device.stored->hash : 0;
  auto reply = [&](PacketType type, ByteView payload) {
    return send(type, device.key, header.seq.epoch, desc_hash, payload, to, out);
  };

  Ack ack;
  ack.in_reply_to = header.seq.counter;
  // Without a Hello, a bridge that has just started doesn't know that the device listens, and
  // its commands would wait for the next heartbeat
  ack.commands_waiting = !device.commands.empty() || !device.said_hello;
  ack.describe_again = needs_description(header.type) &&
                       (!device.stored || device.stored->hash != header.desc_hash);
  ack.update_waiting = connected() && may_fetch(header.origin, device);
  ack.wants_signals = true;
  ack.takes_extras = true;
  if (header.type == PacketType::Fetch) {
    const auto [blocks, rate, relay_rate] = blocks_for(packet, to);
    for (Block block : blocks) {
      block.ack = ack;
      if (Result<void> sent = reply(PacketType::Block, encode(block)); !sent) return sent;
      out.send.back().rate = rate;
      out.send.back().repeats = kRepeats;
      if (to != header.origin) set_relay_rate(out.send.back().bytes, relay_rate);
    }
    if (!blocks.empty()) return {};
  }
  if (header.type != PacketType::Hello || ack.describe_again) {
    return reply(PacketType::Ack, encode(ack));
  }

  if (device.commands.needs_batch()) {
    Result<Seq> id = seq_.next();
    if (!id) return id.error();
    device.commands.freeze(*id);
  }
  if (const std::optional<CommandQueue::Batch>& batch = device.commands.batch()) {
    ack.commands_waiting = device.commands.has_more();
    Result<Bytes> set = encode(Set{ack, batch->id, batch->items()});
    return set ? reply(PacketType::Set, *set) : set.error();
  }
  Result<Hello> hello = decode_hello(packet.payload);
  if (!hello || hello->paths.empty()) return reply(PacketType::Ack, encode(ack));
  std::vector<std::string>& paths = hello->paths;
  const auto clock = std::find(paths.begin(), paths.end(), kTimePath);
  const size_t place = static_cast<size_t>(clock - paths.begin());
  const bool wants_time = clock != paths.end();
  if (wants_time) paths.erase(clock);
  std::vector<std::string> readable;
  std::copy_if(paths.begin(), paths.end(), std::back_inserter(readable),
               [&device = device](const std::string& path) { return may_read(device, path); });
  StateCache::Answer states = states_.ask(readable);
  for (size_t i = 0; i < paths.size(); ++i) {
    // The device can't tell this from a state that nobody shares
    if (!may_read(device, paths[i])) states.values.insert(states.values.begin() + i, std::nullopt);
  }
  if (wants_time) states.values.insert(states.values.begin() + place, time_at(now));
  append(out.subscribe, std::move(states.subscribe));
  append(out.unsubscribe, std::move(states.unsubscribe));
  return reply(PacketType::State, encode(State{ack, std::move(states.values)}));
}

Result<void> Bridge::send(PacketType type, const Key& key, uint32_t device_epoch,
                          uint16_t desc_hash, ByteView payload, const Mac& to, Effects& out) {
  if (is_silent_for(key)) return Error::Busy;
  Result<Seq> seq = seq_.next();
  if (!seq) return seq.error();
  const Header header{type, own_.mac, *seq, device_epoch, desc_hash, kTtl};
  Result<Bytes> frame = packet_info(type).framing == Framing::Plain
                            ? frame_plain(header, payload)
                            : seal(key, header, payload);
  if (!frame) return frame.error();
  out.send.push_back(Frame{to, std::move(*frame)});
  set_long_range(out.send.back(), uses_long_range(to));
  return {};
}

bool Bridge::uses_long_range(const Mac& radio) const {
  const auto known = devices_.find(radio);
  return known != devices_.end() && known->second.long_range;
}

// MQTT

Effects Bridge::on_mqtt_message(std::string_view topic, std::string_view payload, uint64_t now) {
  Effects out;
  // Compared with the parts, so that no message costs a new string for each of them
  const std::string_view own = own_.part_of(topic);
  if (own == kClaimPart) {
    on_claim(payload, now, out);
  } else if (std::optional<Mac> owned = parse_owner_topic(topic)) {
    on_owner(*owned, payload, out);
  } else if (std::optional<Mac> reader = parse_may_read_topic(topic)) {
    on_may_read(*reader, payload, now, out);
  } else if (std::optional<Mac> known = parse_reachable_topic(topic)) {
    // What was true before a restart, and an echo of our own later
    auto device = devices_.find(*known);
    if (device != devices_.end() && !connected()) {
      device->second.reachable = parse_reachable(payload);
      if (device->second.reachable == Reachable::Awake) {
        device->second.stays_awake = true;
        device->second.listened_at = now;
      }
    }
  } else if (own == kAvailabilityPart) {
    // The last word of another bridge that had this name for a moment
    if (payload == "offline" && connected()) {
      publish({std::string(topic), "online"}, true, out);
    }
  } else if (own == kPermitJoinPart) {
    if (payload == "ON") {
      open_pairing(now, out);
    } else if (payload == "OFF") {
      if (permit_join_until_ && !refusal_shown_at_) {
        set_last_pairing({"Turned off before a device paired", "cancelled"}, out);
      }
      close_pairing(out);
    } else {
      out.refused = Error::BadValue;
    }
  } else if (own == kPairingCodePart) {
    if (payload.size() > kMaxPairingCode) {
      out.refused = Error::TooLarge;
      return out;
    }
    code_ = payload;
    candidate_.reset();  // its key came from the old code
    publish_status(out);
  } else if (led_ && own == kLedPart) {
    if (payload != "ON" && payload != "OFF") {
      out.refused = Error::BadValue;
      return out;
    }
    const bool on = payload == "ON";
    if (on != led_->on) out.led = led_->on = on;
    publish_status(out);
  } else if (long_range_ && own == kLongRangePart) {
    if (payload != "ON" && payload != "OFF") {
      out.refused = Error::BadValue;
      return out;
    }
    const bool on = payload == "ON";
    if (on != *long_range_) out.long_range = long_range_ = on;
  } else if (own == kTimePart) {
    if (Result<void> used = on_time(payload, now); !used) out.refused = used.error();
  } else if (own == kConnectionsPart) {
    on_connections(payload);
  } else if (own == kLinksPart) {
    on_links(payload, out);
  } else if (own == kTryLinkPart) {
    try_link(payload, now, out);
  } else if (own == kMovePart) {
    on_move(payload, now, out);
  } else if (own == kBackupPart) {
    read_backup(payload, out);
  } else if (std::optional<FirmwareTopic> firmware = parse_firmware_topic(topic)) {
    on_firmware(*firmware, payload, out);
  } else if (hear_known_state(topic, payload, out)) {
    // That was all
  } else if (std::optional<CommandTarget> target = parse_command_topic(topic)) {
    if (Result<void> used = command(*target, payload, now, out); !used) out.refused = used.error();
  } else if (std::optional<std::string> path = states_.update(topic, payload)) {
    for (auto& [mac, device] : devices_) {
      const auto& watched = device.watched;
      if (device.nudge || std::find(watched.begin(), watched.end(), *path) == watched.end() ||
          !may_read(device, *path)) {
        continue;
      }
      send_nudge(device, now, out);
    }
  }
  return out;
}

Result<void> Bridge::command(const CommandTarget& target, std::string_view payload, uint64_t now,
                             Effects& out) {
  auto found = devices_.find(target.device);
  if (found == devices_.end()) return Error::UnknownDevice;
  if (target.key == kForgetKey) {
    if (payload != "PRESS") return Error::BadValue;
    forget(target.device, now, out);
    return {};
  }
  Device& device = found->second;
  if (target.key == kMoveKey) {
    move(target.device, device, payload, now, out);
    return {};
  }
  if (!device.stored) return Error::UnknownEntity;
  if (target.key == kUpdateKey) {
    return payload == "INSTALL" ? install(target.device, device, now, out) : Error::BadValue;
  }
  if (target.key == kPlaceKey) {
    return find_place(target.device, device, payload, now, out);
  }
  const Description description = device.stored->decode();
  const Entity* entity = find_entity(description, target.key);
  if (!entity) return Error::UnknownEntity;
  const std::optional<uint64_t> usual =
      command_deadline(description, *entity, device.listening, now);
  const bool ends_open = ends_links(target.device, *entity, payload);
  const CommandQueue::Lifetime life =
      ends_open ? back_lifetime(usual, now) : CommandQueue::Lifetime{usual};
  Result<void> done = set_control(target.device, device, *entity, payload, life, now, out);
  if (!done) return done;
  if (ends_open) {
    end_links(target.device, *entity, payload, out);
  } else {
    // Now it is as somebody wants it, and no link sets it back
    close_links(target.device, target.key, {}, out);
  }
  return {};
}

std::optional<uint64_t> Bridge::command_deadline(const Description& description,
                                                 const Entity& entity, bool listening,
                                                 uint64_t now) {
  if (acts_now_or_never(entity)) return now + kPromptCommandLifetimeMs;
  if (is_setting(entity)) return std::nullopt;
  const uint64_t expiry = uint64_t{description.expire_after_s} * 1000;
  const uint64_t lifetime = expiry > 0 ? expiry : kCommandLifetimeMs;
  return now + (listening ? std::min(lifetime, kPromptCommandLifetimeMs) : lifetime);
}

Result<void> Bridge::set_control(const Mac& mac, Device& device, const Entity& entity,
                                 std::string_view command, const CommandQueue::Lifetime& life,
                                 uint64_t now, Effects& out) {
  Result<Value> value = parse_command(entity, command);
  if (!value) return value.error();
  note_command(device, entity, *value);
  if (const Part* whole = std::get_if<Part>(&*value)) {
    Result<void> pushed = push_parts(device, entity, *whole, life.deadline);
    if (!pushed) return pushed;
  } else {
    device.commands.push(entity.kind, ReportItem{entity.id, std::move(*value)}, life);
  }
  save_settings(mac, device, out);
  device.nudge.reset();
  send_nudge(device, now, out);
  return {};
}

Result<void> Bridge::push_parts(Device& device, const Entity& entity, const Part& whole,
                                std::optional<uint64_t> deadline) {
  Result<std::vector<Part>> parts = split(whole.data);
  if (!parts) return parts.error();
  while (device.commands.waiting_parts() + parts->size() > kMaxWaitingParts) {
    // The newest message counts. Of a signal, nobody knows
    if (entity.kind != EntityKind::Notify || !device.commands.drop_oldest_content(entity.id)) {
      return Error::QueueFull;
    }
  }
  for (Part& part : *parts) {
    device.commands.push(entity.kind, ReportItem{entity.id, std::move(part)}, {deadline});
  }
  return {};
}

void Bridge::save_settings(const Mac& mac, Device& device, Effects& out) {
  Bytes settings;
  if (device.stored) settings = encode_settings(device.stored->hash, device.commands.settings());
  if (settings == device.saved_settings) return;
  device.saved_settings = settings;
  out.settings.push_back(SettingsRecord{mac, std::move(settings)});
}

Result<void> Bridge::on_time(std::string_view payload, uint64_t now) {
  constexpr int64_t kYear2020 = 1577836800;
  constexpr int64_t kYear2100 = 4102444800;
  int64_t seconds = 0;
  const std::string_view first = next_word(payload);
  const char* end = first.data() + first.size();
  const std::from_chars_result parsed = std::from_chars(first.data(), end, seconds);
  if (parsed.ec != std::errc() || parsed.ptr != end || seconds < kYear2020 || seconds >= kYear2100) {
    return Error::BadValue;
  }
  if (!payload.empty()) {
    const std::optional<LocalTime> local = parse_local_time(payload);
    if (!local) return Error::BadValue;
    local_time_ = local;
  }
  epoch_ms_ = seconds * 1000 - static_cast<int64_t>(now);
  return {};
}

std::optional<std::string> Bridge::time_at(uint64_t now) const {
  if (!epoch_ms_) return std::nullopt;
  return std::to_string((*epoch_ms_ + static_cast<int64_t>(now)) / 1000);
}

bool Bridge::may_read(const Device& device, const std::string& path) {
  return !device.may_read || std::find(device.may_read->begin(), device.may_read->end(), path) !=
                                 device.may_read->end();
}

// An empty message ends the list. Home Assistant sends that if mqtt_statestream shares states,
// because that is for all devices.
void Bridge::on_may_read(const Mac& mac, std::string_view text, uint64_t now, Effects& out) {
  const auto found = devices_.find(mac);
  if (found == devices_.end()) return;
  Device& device = found->second;
  std::vector<std::string> refused;
  std::copy_if(device.watched.begin(), device.watched.end(), std::back_inserter(refused),
               [&device = device](const std::string& path) { return !may_read(device, path); });
  device.may_read.reset();
  device.old_may_read = false;
  if (!text.empty()) device.may_read = parse_may_read(text, device.key_mark);
  // The bridge may have the state already, for another device
  const bool has_more = std::any_of(refused.begin(), refused.end(), [&](const std::string& path) {
    return may_read(device, path);
  });
  if (has_more && !device.nudge) send_nudge(device, now, out);
}

// A listening device names all of its paths in every Hello. One that sleeps names
// those that it still has no answer for, so they add up until it boots again.
void Bridge::tell_watched(const Header& header, Device& device, Effects& out) {
  if (device.watched.empty() && (!device.listening || !device.told)) return;
  std::vector<std::string> paths = device.watched;
  if (!device.listening && device.told && device.told_epoch == header.seq.epoch) {
    paths.insert(paths.end(), device.told->begin(), device.told->end());
  }
  // The bridge has it, so Home Assistant has nothing to share
  paths.erase(std::remove(paths.begin(), paths.end(), kTimePath), paths.end());
  if (paths.empty() && !device.told) return;
  std::sort(paths.begin(), paths.end());
  paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
  if (paths.size() > kMaxTold) paths.resize(kMaxTold);
  device.told_epoch = header.seq.epoch;
  if (paths == device.told) return;
  device.told = std::move(paths);
  publish(watch_message(header.origin, *device.told), true, out);
}

void Bridge::forget(const Mac& mac, uint64_t now, Effects& out) {
  auto found = devices_.find(mac);
  Device& device = found->second;
  out.unsubscribe.push_back(command_filter(mac));
  out.unsubscribe.push_back(owner_topic(mac));
  out.unsubscribe.push_back(may_read_topic(mac));
  publish({owner_topic(mac), ""}, true, out);
  publish({may_read_topic(mac), ""}, true, out);
  publish({discovery_topic(mac), ""}, true, out);
  publish({reachable_topic(mac), ""}, true, out);
  if (device.stored) publish_all(state_removals(mac, device.stored->decode()), true, out);
  publish(watch_message(mac, {}), true, out);
  out.erase.push_back(mac);
  // A device that listens then says Hello, and its answer tells it
  device.nudge.reset();
  send_nudge(device, now, out);
  if (forgotten_.size() >= kMaxDevices) forgotten_.erase(forgotten_.begin());
  forgotten_[mac] = device.key;
  out.news.push_back("Forgot " + mac_text(mac));
  if (download_ && download_->device == mac) end_download(out);
  drop_recent(mac);
  devices_.erase(found);
  follow_products(out);
  if (!backup_key_) return;
  publish_backup(out);
  publish_status(out);
}

// Silence

void Bridge::follow_silence(Device& device, const Description& description, uint64_t now) {
  device.expires_after_ms = description.expire_after_s * 1000u;
  device.presence.reset();
  const Entity* entity = find_presence(description);
  if (!entity) return;
  const auto away_after_ms = static_cast<uint32_t>(entity->range->max * 1000);
  device.presence = Presence{entity->key, away_after_ms, std::nullopt, now};
}

void Bridge::tell_presence(const Mac& mac, Device& device, bool home, Effects& out) {
  if (device.elsewhere || device.presence->home == home) return;
  device.presence->home = home;
  publish({state_topic(mac, device.presence->key), home ? "home" : "not_home"}, true, out);
}

void Bridge::find_absent(uint64_t now, Effects& out) {
  for (auto& [mac, device] : devices_) {
    if (!device.presence || !device.owned || device.to_announce) continue;
    uint64_t since = device.presence->listens_since;
    if (device.contact) since = std::max(since, device.contact->at);
    if (now - since >= device.presence->away_after_ms) tell_presence(mac, device, false, out);
  }
}

void Bridge::tell_reachable(const Mac& mac, Device& device, Reachable reachable, Effects& out) {
  if (!connected() || device.elsewhere || device.reachable == reachable) return;
  device.reachable = reachable;
  publish({reachable_topic(mac), reachable_text(reachable)}, true, out);
}

void Bridge::tell_heard(const Mac& mac, Device& device, Effects& out) {
  tell_reachable(mac, device, device.stays_awake ? Reachable::Awake : Reachable::Unknown, out);
}

bool Bridge::is_silent(const Device& device, uint64_t listens_since, uint64_t now) {
  const uint32_t gone_after = device.stays_awake ? kGoneAfterMs : device.expires_after_ms;
  if (gone_after == 0) return false;  // it can be silent for months, and still work
  listens_since = std::max(listens_since, device.joined_at);
  const uint64_t since =
      device.contact ? std::max(listens_since, device.contact->at) : listens_since;
  return now - since >= gone_after;
}

void Bridge::find_gone(uint64_t now, Effects& out) {
  for (auto& [mac, device] : devices_) {
    if (!device.owned || device.to_announce || !device.reachable) continue;
    if (is_silent(device, listens_since_, now)) tell_reachable(mac, device, Reachable::Gone, out);
  }
}

void Bridge::on_mqtt_disconnected() {
  link_ = Link::Away;
  for (auto& [mac, device] : devices_) device.loss.pause();
}

void Bridge::changed_channel() {
  for (auto& [mac, device] : devices_) device.loss = {};
}

// The answer to a report makes the device forget its values, but the message can
// still get lost with the connection.
void Bridge::remember(const Mac& mac, const Message& value, uint64_t now) {
  recent_.erase(std::remove_if(recent_.begin(), recent_.end(),
                               [&](const Recent& r) { return r.message.topic == value.topic; }),
                recent_.end());
  // Those that MQTT has not got yet are not dropped so soon
  if (recent_.size() >= kMaxRecent &&
      (recent_.size() >= kMaxWaitingValues || !waits_for_mqtt(recent_.front()))) {
    recent_.erase(recent_.begin());
  }
  recent_.push_back(Recent{mac, value, now});
}

bool Bridge::waits_for_mqtt(const Recent& recent) const {
  return link_ == Link::Away || devices_.at(recent.device).to_announce;
}

void Bridge::drop_recent(const Mac& mac) {
  recent_.erase(std::remove_if(recent_.begin(), recent_.end(),
                               [&](const Recent& r) { return r.device == mac; }),
                recent_.end());
}

// Not while MQTT is away, and after a connect not before they went out again.
void Bridge::drop_old_recent(uint64_t now) {
  recent_.erase(std::remove_if(recent_.begin(), recent_.end(),
                               [&](const Recent& r) {
                                 return now - r.at >= kRecentMs &&
                                        !devices_.at(r.device).to_announce;
                               }),
                recent_.end());
}

void Bridge::announce(const Mac& mac, Device& device, uint64_t now, Effects& out) {
  device.to_announce = false;
  // A restored device that never comes back can still be forgotten.
  std::vector<Message> discovery;
  {
    // Nothing else is in memory next to the two
    const Description description = device.stored ? device.stored->decode() : Description{};
    append(out.clear, command_topics(mac, description));
    if (device.stored) discovery = device_discovery(mac, own_, description);
  }
  out.subscribe.push_back(command_filter(mac));
  if (!device.stored) return;
  // An old bridge didn't say it, and then Home Assistant would wait for it
  if (!device.reachable) tell_reachable(mac, device, Reachable::Unknown, out);
  publish_all(std::move(discovery), true, out);
  if (device.told) publish(watch_message(mac, *device.told), true, out);
  follow_products(out);
  publish_update(mac, device, out);
  for (const Recent& r : recent_) {
    if (r.device != mac || (!r.message.retain && now - r.at >= kLateValueMs)) continue;
    out.publish.push_back(Publish{r.message.topic, r.message.payload, r.message.retain, false});
  }
}

Effects Bridge::tick(uint64_t now) {
  Effects out;
  drop_old_epochs(now, out);
  if (permit_join_until_ && now >= *permit_join_until_) {
    if (candidate_) {
      // It got an answer, so it is near enough
      const std::string mac = mac_text(candidate_->mac);
      set_last_pairing({"Device " + mac +
                            " did not finish. Try again, and check its pairing code if it has one",
                        "timeout", mac},
                       out);
    } else if (refusal_shown_at_) {
      // The reason of the refusal says more
    } else if (faint_) {
      set_last_pairing(refusal_of(faint_->mac, Error::TooFarAway), out);
    } else {
      set_last_pairing({"No device asked to pair in time", "timeout"}, out);
    }
    close_pairing(out);
  }
  for (auto& [mac, device] : devices_) {
    if (device.nudge && now >= device.nudge->next) send_nudge(device, now, out);
    if (device.place) ask_from_place(mac, device, now, out);
  }
  if (download_ && now - download_->used_at >= kDownloadLapsesMs) end_download(out);
  tick_link(now, out);
  continue_move(now, out);
  set_back(now, out);
  if (!connected()) return out;
  find_absent(now, out);
  find_gone(now, out);
  drop_old_recent(now);
  auto next = std::find_if(devices_.begin(), devices_.end(),
                           [](const auto& entry) {
                             return entry.second.to_announce && !entry.second.elsewhere;
                           });
  if (next != devices_.end()) announce(next->first, next->second, now, out);
  return out;
}

// Asks a listening device for a Hello, now and after each gap.
void Bridge::send_nudge(Device& device, uint64_t now, Effects& out) {
  const uint8_t sent = device.nudge ? device.nudge->sent : 0;
  device.nudge.reset();
  if (sent > std::size(kNudgeGapsMs) || !nudge(device, now, out)) return;
  const uint32_t gap = sent < std::size(kNudgeGapsMs) ? kNudgeGapsMs[sent] : 0;
  device.nudge = Nudge{static_cast<uint8_t>(sent + 1), now + gap};
}

bool Bridge::nudge(const Device& device, uint64_t now, Effects& out) {
  return device.contact && nudge(device, device.contact->source, now, out);
}

bool Bridge::nudge(const Device& device, const Mac& through, uint64_t now, Effects& out) {
  if (!device.listening || !device.contact) return false;
  if (now - device.contact->at > kListeningLapsesMs) return false;
  Ack ack;
  ack.nudge = true;
  const uint16_t desc_hash = device.stored ? device.stored->hash : 0;
  return send(PacketType::Ack, device.key, device.contact->epoch, desc_hash, encode(ack),
              through, out)
      .ok();
}

// Pairing

Result<void> Bridge::pair(const Packet& packet, const RadioInfo& radio, uint64_t now,
                          Effects& out) {
  if (!permit_join_until_) return Error::PairingClosed;
  const bool with_code = packet.header.type == PacketType::CodePairReq;
  CodePairReq request{};
  if (with_code) {
    Result<CodePairReq> decoded = decode_code_pair_req(packet.payload);
    if (!decoded) return decoded.error();
    request = *decoded;
  } else {
    Result<PublicKey> device_key = decode_pair_req(packet.payload);
    if (!device_key) return device_key.error();
    request.device = *device_key;
  }
  const Mac& mac = packet.header.origin;
  const auto known = devices_.find(mac);

  std::optional<Error> refusal;
  const bool low_power = packet.header.tries > 0;
  if (radio.rssi < (low_power ? kMinPairingRssiLowPower : kMinPairingRssi)) {
    refusal = Error::TooFarAway;
  }
  if (known == devices_.end()) {
    if (device_count() >= kMaxDevices) {
      refusal = Error::TooManyDevices;
    } else if (!has_room_for(kUsualDescription)) {
      refusal = Error::NoMemory;
    }
  } else if (known->second.has_its_key && !known->second.elsewhere) {
    // Anyone can use its address, and would get its name and what the user allowed it
    refusal = Error::AlreadyPaired;
  }
  if (!refusal) refusal = refusal_for_code(packet);
  if (refusal == Error::TooFarAway) {
    if (!faint_ || (faint_->mac != mac && now - faint_->since >= kFarAwayMs)) {
      faint_ = Faint{mac, now};
    }
    if (faint_->mac == mac && now - faint_->since >= kFarAwayMs) {
      refuse_pairing(mac, *refusal, now, out);
    }
    return *refusal;
  }
  if (faint_ && faint_->mac == mac) faint_.reset();
  if (refusal) {
    refuse_pairing(mac, *refusal, now, out);
    return *refusal;
  }

  // It asks with the code too, and this request is for bridges that don't know that one
  if (!with_code && says_code_support(packet, CodeSupport::HasCode)) return {};

  const bool same = candidate_ && candidate_->mac == mac &&
                    candidate_->type == packet.header.type && candidate_->device == request.device;
  if (!same) {
    if (candidate_ && now - candidate_->since < kCandidateMs) return Error::PairingBusy;
    if (with_code && code_answers_ == kMaxCodeAnswers) {
      set_last_pairing(refusal_of(mac, Error::TooManyTries), out);
      close_pairing(out);
      return Error::TooManyTries;
    }
    candidate_.reset();
    Result<Candidate> candidate = make_candidate(mac, request, with_code, now);
    if (!candidate) return candidate.error();
    candidate_ = std::move(*candidate);
    if (with_code) ++code_answers_;
  }
  return send(with_code ? PacketType::CodePairResp : PacketType::PairResp, candidate_->key,
              packet.header.seq.epoch, 0, candidate_->response, radio.source, out);
}

// If the device and the bridge can't agree on a code. An old answer would let anybody who
// asks for it try codes at home, also the code of a new device. So there is none for a code.
std::optional<Error> Bridge::refusal_for_code(const Packet& packet) const {
  const bool has_code = packet.header.type == PacketType::CodePairReq ||
                        says_code_support(packet, CodeSupport::HasCode);
  if (has_code) return code_.empty() ? std::optional(Error::NeedsCode) : std::nullopt;
  if (code_.empty()) return std::nullopt;
  return says_code_support(packet, CodeSupport::NoCode) ? Error::HasNoCode : Error::TooOldForCode;
}

Result<Bridge::Candidate> Bridge::make_candidate(const Mac& mac, const CodePairReq& request,
                                                 bool with_code, uint64_t now) const {
  Result<KeyPair> own = with_code ? code_key_pair(code_, request.session, mac) : generate_key_pair();
  if (!own) return own.error();
  const PublicKey& bridge_key = own->public_key;
  Result<SharedSecret> shared = shared_secret(own->private_key, request.device);
  if (!shared) return shared.error();
  if (with_code) {
    Result<CodePairingResult> result =
        derive_code_pairing(*shared, request, bridge_key, own_.mac);
    if (!result) return result.error();
    return Candidate{mac, PacketType::CodePairReq, request.device,
                     encode(CodePairResp{request.device, bridge_key, result->confirm}),
                     result->key, now};
  }
  // A PairReq gets an answer only while no code is set
  Result<PairingResult> result = derive_pairing(
      *shared, PairingTranscript{request.device, bridge_key, mac, own_.mac, std::string()});
  if (!result) return result.error();
  return Candidate{mac, PacketType::PairReq, request.device,
                   encode(PairResp{request.device, bridge_key, result->confirm}), result->key, now};
}

void Bridge::refuse_pairing(const Mac& mac, Error reason, uint64_t now, Effects& out) {
  if (refusal_shown_at_ && now - *refusal_shown_at_ < kRefusalGapMs) return;
  refusal_shown_at_ = now;
  set_last_pairing(refusal_of(mac, reason), out);
  publish_status(out);
}

// The candidate has proved that it has the key, so the old key of its MAC and
// everything that belonged to it go. The old description stays until the new
// one arrives, to remove its entities from Home Assistant.
Bridge::Device& Bridge::admit(const Mac& mac, Effects& out) {
  forgotten_.erase(mac);
  moved_.erase(mac);
  if (move_ && move_->mac == mac) move_.reset();  // it was for the old key
  if (devices_.count(mac) == 0) make_room(out);
  Device renewed;
  renewed.key = candidate_->key;
  renewed.key_mark = key_mark(renewed.key);
  renewed.newly_paired = true;
  renewed.has_its_key = false;
  Device& device = devices_[mac];
  renewed.stored = std::move(device.stored);
  renewed.to_announce = device.to_announce;
  // Home Assistant says it for every device or for none, and has yet to do it for the new key
  const bool are_told = std::any_of(devices_.begin(), devices_.end(),
                                    [](const auto& entry) { return entry.second.may_read; });
  if (are_told) renewed.may_read.emplace();
  renewed.saved_settings = std::move(device.saved_settings);  // for handle() to remove
  device = std::move(renewed);
  out.subscribe.push_back(owner_topic(mac));
  out.subscribe.push_back(may_read_topic(mac));
  save_device(mac, device, device.stored ? device.stored->encoded : Bytes(), out);
  set_last_pairing({"Paired " + mac_text(mac), "paired", mac_text(mac)}, out);
  publish_backup(out);
  close_pairing(out);
  return device;
}

void Bridge::open_pairing(uint64_t now, Effects& out) {
  permit_join_until_ = now + kPermitJoinMs;
  code_answers_ = 0;
  refusal_shown_at_.reset();
  faint_.reset();
  out.news.push_back("Pairing is open for 2 minutes");
  publish_status(out);
}

void Bridge::close_pairing(Effects& out) {
  if (permit_join_until_) out.news.push_back("Pairing is closed");
  permit_join_until_.reset();
  candidate_.reset();
  code_.clear();
  publish_status(out);
}

Effects Bridge::set_led(const std::optional<BridgeLed>& led) {
  Effects out;
  const bool is_new = led_.has_value() != led.has_value();
  led_ = led;
  if (!connected()) return out;  // the next connect does the rest
  if (is_new) {
    publish(bridge_discovery(own_, led_.has_value(), has_temperature_), true, out);
    if (link_ != Link::Taken) (led_ ? out.subscribe : out.unsubscribe).push_back(own_.topic(kLedPart));
  }
  publish_status(out);
  return out;
}

Effects Bridge::set_antenna(const BridgeAntenna& antenna) {
  Effects out;
  antenna_ = antenna;
  if (connected()) publish_status(out);
  return out;
}

std::string Bridge::backup_text() const {
  if (!backup_key_) return "Off";
  if (backup_error_ == Error::AuthFailed) return "Not readable, made with another backup key";
  if (backup_error_) return std::string("Failed, ") + error_name(*backup_error_);
  if (may_restore_) return "None yet";
  return devices_.size() == 1 ? "1 device" : std::to_string(devices_.size()) + " devices";
}

const char* Bridge::backup_state() const {
  if (!backup_key_) return "off";
  if (backup_error_ == Error::AuthFailed) return "unreadable";
  if (backup_error_) return "failed";
  return may_restore_ ? "none" : "on";
}

void Bridge::set_last_pairing(LastPairing last, Effects& out) {
  out.news.push_back(last.text);
  last_pairing_ = std::move(last);
}

void Bridge::publish_status(Effects& out) {
  // The topic may belong to another bridge. settle() makes up for it.
  if (link_ != Link::Settled) return;
  const BridgeStatus status{permit_join_until_.has_value(), !code_.empty(), last_pairing_,
                            backup_text(), backup_state(), led_, antenna_};
  publish(bridge_state_message(own_, status), true, out);
}

}  // namespace e2m

#endif
