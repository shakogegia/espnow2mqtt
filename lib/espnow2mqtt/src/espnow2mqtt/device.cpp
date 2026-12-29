#include "espnow2mqtt/device.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <type_traits>
#include <utility>

#include "espnow2mqtt/pairing.h"
#include "espnow2mqtt/state_cache.h"

namespace e2m {
namespace {

// The bridge answers in a few ms, but its main loop can be busy for longer.
constexpr uint32_t kKnownChannelWaitsMs[] = {50, 60, 80, 100};
static_assert(std::size(kKnownChannelWaitsMs) == kKnownChannelSends);
// Then the same with the other power, before the search. Some boards, such as small ones
// with an ESP32-C3, distort their own signal at full power, and nobody understands it.
constexpr size_t kOtherPowerEnds = 2 * kKnownChannelSends;
constexpr uint8_t kLowPowerWins = 3;  // so many show that a board needs low power
// After an answer in this time, the bridge is most likely still on its channel, but busy. A relay
// that searches elsewhere would leave the devices behind it alone.
constexpr uint32_t kHeardLatelyMs = 10 * 1000;
constexpr size_t kPatientSends = 10;  // take as long as the round that they replace
constexpr uint32_t kPatientWaitMs = 100;
constexpr uint32_t kSearchWaitMs = 40;
constexpr size_t kSearchSends = 2;  // per channel
constexpr size_t kSearchRounds = 2;

// Most routers use 1, 6 or 11. A radio also hears the channels next to its
// own, but weakly, so these come first.
constexpr uint8_t kChannels[] = {1, 6, 11, 2, 3, 4, 5, 7, 8, 9, 10, 12, 13};

constexpr uint32_t kPairReqWaitMs = 120;
// In one search. Each is a code that somebody could try.
constexpr size_t kMaxWrongCodes = 3;
constexpr uint32_t kNudgedHelloGapMs = 250;
// A sensor can have a new value many times per second, and all devices share the radio.
constexpr uint32_t kMeasurementGapMs = 250;
constexpr uint32_t kAskAgainMs = 150;
constexpr uint32_t kUnknownStateMs = 700;
constexpr uint32_t kBlockWaitMs = 30;
constexpr uint32_t kBlockLostMs = 10 * 1000;
// They are a few ms apart. But the bridge can be busy, or its radio has to repeat one.
constexpr uint32_t kNextChunkMs = 50;
constexpr uint32_t kRelayedAnswerMs = 100;  // for the first one, if each goes two ways or more
// With a weak signal, the radios repeat each one many times
constexpr uint32_t kPacesToWait = 3;
constexpr uint32_t kMaxChunkMs = 250;
constexpr uint32_t kFetchesPerBroadcast = 16;
constexpr uint8_t kWholeAnswers = 4;   // show that more chunks would get through
constexpr uint8_t kFetchSends = 2;     // of one that asks for several chunks
// The device gives up a faster way to send the data when it has more trouble than this. An
// answer that doesn't come adds 3, and a whole one takes 1 back, so it can lose one in four.
// That is still faster than the slower ways.
constexpr uint8_t kMaxTrouble = 8;
constexpr uint8_t kLostAnswerTrouble = 3;
// After so many whole answers in a slower way, it tries the faster ones again. Each time that
// they fail, it waits twice as long.
constexpr uint16_t kAnswersToRetry = 16;
constexpr uint32_t kUpdateRetryMs = 500;   // the first time that an update gets interrupted
constexpr uint32_t kFirstRetryMs = 2000;  // doubles with every failed search
constexpr uint8_t kMaxFailedSearches = 3;
constexpr uint32_t kFirstLateSleepMs = 60 * 1000;
constexpr uint8_t kMaxLateSleeps = 15;  // 22 days, which still fits
constexpr uint8_t kMaxUnusedAnswers = 5;
// A device says after 1, 2, 4 and 8 wakes how long it was awake, and then after every 16. So
// this costs next to nothing, and a new device doesn't take days to say it.
constexpr uint8_t kMaxUntoldWakes = 16;
// In a row, until a device that needed a relay sends to the bridge's address first again. A
// bridge that misses a third of the broadcasts seldom gives so many.
constexpr uint8_t kDirectAnswers = 8;
// After so many answers in the normal mode, one try goes out in Long Range mode again. It costs
// a device 50 ms if the bridge doesn't hear that.
constexpr uint8_t kNormalAnswers = 32;

constexpr uint32_t kRtcMark = 0xE2D1;

static_assert(std::is_trivially_copyable_v<DeviceFlash> && std::is_trivially_copyable_v<DeviceRtc>);
static_assert(std::has_unique_object_representations_v<DeviceRtc>, "padding would break the check");

uint32_t check_of(const DeviceRtc& rtc) {
  uint8_t bytes[sizeof rtc];
  std::memcpy(bytes, &rtc, sizeof rtc);
  return kRtcMark << 16 |
         description_hash(ByteView(bytes, sizeof bytes).skip(sizeof rtc.check));
}

}  // namespace

DeviceRtc failed_start(uint8_t count) {
  DeviceRtc rtc;
  rtc.failed_starts = count;
  rtc.check = check_of(rtc);
  return rtc;
}

uint8_t failed_starts(const DeviceRtc& rtc) {
  return rtc.check == check_of(rtc) ? rtc.failed_starts : 0;
}

namespace {

const Ack* ack_of(const Ack& ack) { return &ack; }
template <class Payload>
const Ack* ack_of(const Payload& payload) {
  return &payload.ack;
}

// The Ack at the start of any answer, or an error if the whole is malformed.
Result<Ack> read_ack(const Packet& packet) {
  auto ack_in = [](const auto& decoded) -> Result<Ack> {
    if (!decoded) return decoded.error();
    return *ack_of(*decoded);
  };
  switch (packet.header.type) {
    case PacketType::Ack:
      return ack_in(decode_ack(packet.payload));
    case PacketType::State:
      return ack_in(decode_state(packet.payload));
    case PacketType::Set:
      return ack_in(decode_set(packet.payload));
    case PacketType::Block:
      return ack_in(decode_block(packet.payload));
    default:
      return Error::WrongDirection;
  }
}

}  // namespace

// Life cycle

// boot() and wake() build the session on the heap, because it is large for the stack of
// an ESP8266, which has 4 KB in all.

DeviceSession::DeviceSession(const DeviceConfig& config, Bytes description,
                             const DeviceFlash& flash, Seq next)
    : config_(config),
      description_(std::move(description)),
      flash_(flash),
      seq_(next) {
  if (config_.relay && config_.listening) relay_ = std::make_unique<Relay>();
  if (const Entity* presence = find_presence(config_.description)) {
    // A lost packet or two must not say that the device is away
    const auto away_after_ms = static_cast<uint32_t>(presence->range->max) * 1000;
    hello_gap_ms_ = std::min(kHelloGapMs, away_after_ms / 3);
  }
}

Result<Bytes> DeviceSession::check(const DeviceConfig& config) {
  if (config.pairing_code.size() > kMaxPairingCode) return Error::TooLarge;
  Result<Bytes> encoded = encode(config.description);
  if (!encoded) return encoded.error();
  Result<void> storable = check_storable(*encoded, config.description);
  if (!storable) return storable.error();
  return encoded;
}

Result<DeviceSession> DeviceSession::boot(const DeviceConfig& config, const DeviceFlash& flash) {
  Result<Bytes> description = check(config);
  if (!description) return description.error();
  DeviceFlash raised = flash;
  ++raised.epoch;
  if (raised.channel == 0) raised.channel = kChannels[0];
  const std::unique_ptr<DeviceSession> session(
      new DeviceSession(config, std::move(*description), raised, Seq{raised.epoch, 0}));
  session->unsaved_ = true;
  session->start_ = config.start;
  return std::move(*session);
}

Result<DeviceSession> DeviceSession::wake(const DeviceConfig& config, DeviceRtc& rtc) {
  const DeviceRtc saved = rtc;
  rtc = DeviceRtc{};
  if (saved.check != check_of(saved) || saved.failed_starts != 0) return Error::NoSavedState;
  Result<Bytes> description = check(config);
  if (!description) return description.error();
  const std::unique_ptr<DeviceSession> session(new DeviceSession(
      config, std::move(*description), saved.flash, Seq{saved.flash.epoch, saved.counter}));
  session->bridge_epoch_ = saved.bridge_epoch;
  session->failed_searches_ = saved.failed_searches;
  session->searches_to_skip_ = saved.searches_to_skip;
  session->relayed_ = saved.relayed != 0;
  session->relay_first_ = saved.relay_first;
  session->normal_answers_ = saved.normal_answers;
  session->low_power_wins_ = saved.low_power_wins;
  session->late_sleeps_ = saved.late_sleeps;
  session->woke_ = true;
  session->wakes_ = Wakes{saved.wakes, saved.awake_ms};
  session->untold_wakes_ = saved.untold_wakes;
  session->tell_after_ = saved.tell_after;
  // From a newer firmware, before the old one came back
  const bool known = saved.start <= static_cast<uint8_t>(StartReason::Other);
  session->start_ = known ? StartReason{saved.start} : StartReason::Other;
  for (const uint16_t hash : saved.told_lines) {
    if (hash) session->told_lines_.insert(session->told_lines_.begin(), ToldLine{hash});
  }
  return std::move(*session);
}

DeviceRtc DeviceSession::sleep(uint32_t awake_ms) {
  ended_ = true;
  DeviceRtc rtc;
  // Only a session that never sent anything still has an epoch to save. The
  // next boot() raises it again.
  if (unsaved_) return rtc;
  Result<Seq> next = seq_.next();
  if (!next) return rtc;
  rtc.counter = next->counter;
  rtc.bridge_epoch = bridge_epoch_;
  rtc.flash = flash_;
  rtc.failed_searches = failed_searches_;
  rtc.searches_to_skip = searches_to_skip_;
  rtc.relayed = relayed_;
  rtc.relay_first = relay_first_;
  rtc.normal_answers = normal_answers_;
  rtc.low_power_wins = low_power_wins_;
  // The time after a reset can be long, such as for pairing, and says nothing about a wake
  const bool counts = woke_ && awake_ms > 0;
  rtc.wakes = wakes_.count + (counts ? 1 : 0);
  rtc.awake_ms = wakes_.awake_ms + (counts ? awake_ms : 0);
  rtc.untold_wakes = std::min<uint8_t>(untold_wakes_ + (counts ? 1 : 0), kMaxUntoldWakes);
  rtc.tell_after = tell_after_;
  rtc.start = static_cast<uint8_t>(start_);
  // A line that this wake didn't have is gone, so the device says it when it comes back
  size_t kept = 0;
  for (auto told = told_lines_.rbegin(); told != told_lines_.rend() && kept < kToldLines; ++told) {
    if (told->seen) rtc.told_lines[kept++] = told->hash;
  }
  if (late_after_ms()) {
    rtc.late_sleeps = std::min<uint8_t>(late_sleeps_ + 1, kMaxLateSleeps);
  }
  rtc.check = check_of(rtc);
  return rtc;
}

std::optional<uint32_t> DeviceSession::late_after_ms() const {
  const bool late = paired() && std::any_of(outbox_.begin(), outbox_.end(),
                                            [this](const Outgoing& o) { return !is_event(o); });
  if (!late) return std::nullopt;
  return kFirstLateSleepMs << late_sleeps_;
}

bool DeviceSession::idle() const {
  if (unsaved_ || request_ || pairing_) return false;
  if (stalled_ || !paired()) return true;
  if (update_) return false;
  return (outbox_.empty() || (resting_ && only_measurements())) && !picture_ && !next_part_ && !confirm_ && !hello_due_ && !nudged_ &&
         std::all_of(watched_.begin(), watched_.end(), [](const Watched& w) { return w.answered; });
}

// Inputs

Result<void> DeviceSession::set_value(uint8_t entity_id, Value value) {
  ReportItem item{entity_id, std::move(value)};
  if (Result<void> checked = check_item(config_.description, item); !checked) return checked;
  const EntityKind kind = find_entity(config_.description, entity_id)->kind;
  if (happens_once(kind) || kind == EntityKind::Button) return Error::BadValue;
  stalled_ = resting_ = false;
  const size_t in_flight = request_ ? request_->items : 0;
  for (size_t i = in_flight; i < outbox_.size(); ++i) {
    ReportItem* queued = std::get_if<ReportItem>(&outbox_[i]);
    if (queued && queued->entity_id == entity_id) {
      *queued = std::move(item);
      return {};
    }
  }
  outbox_.push_back(std::move(item));
  return {};
}

Result<void> DeviceSession::add_event(uint8_t entity_id, uint8_t option) {
  return add_moment({entity_id, EnumIndex{option}});
}

Result<void> DeviceSession::add_scan(uint8_t entity_id, std::string tag) {
  return add_moment({entity_id, std::move(tag)});
}

Result<void> DeviceSession::add_content(uint8_t entity_id, ByteView content) {
  Result<std::vector<Part>> parts = split(content);
  if (!parts) return parts.error();
  // All of them or none
  if (Result<void> room = check_room(parts->size()); !room) return room;
  for (Part& part : *parts) {
    if (Result<void> added = add_moment({entity_id, std::move(part)}); !added) return added;
  }
  return {};
}

Result<void> DeviceSession::add_moment(ReportItem item) {
  if (Result<void> checked = check_item(config_.description, item); !checked) return checked;
  if (!is_event(item)) return Error::BadValue;
  return queue_event(std::move(item));
}

Result<void> DeviceSession::add_call(Call call) {
  if (Result<Bytes> encoded = encode(call); !encoded) return encoded.error();
  return queue_event(std::move(call));
}

Result<void> DeviceSession::send_picture(uint8_t entity_id, std::shared_ptr<const uint8_t> data,
                                         size_t size) {
  const Entity* entity = find_entity(config_.description, entity_id);
  if (!entity) return Error::UnknownEntity;
  if (entity->kind != EntityKind::Picture || !data || size == 0) return Error::BadValue;
  if (size > kMaxPicture) return Error::TooLarge;
  if (!paired()) return Error::NotPaired;
  if (picture_) return Error::QueueFull;
  stalled_ = false;
  const uint32_t crc = crc32(ByteView(data.get(), size));
  picture_ = Picture{std::move(data), Piece{entity_id, crc, static_cast<uint32_t>(size), 0, {}}};
  return {};
}

Result<void> DeviceSession::queue_event(Outgoing item) {
  if (Result<void> room = check_room(1); !room) return room;
  stalled_ = false;
  outbox_.push_back(std::move(item));
  return {};
}

Result<void> DeviceSession::check_room(size_t events) const {
  if (!paired()) return Error::NotPaired;
  const auto queued = std::count_if(outbox_.begin(), outbox_.end(),
                                    [this](const Outgoing& item) { return is_event(item); });
  return static_cast<size_t>(queued) + events <= kMaxQueuedEvents ? Result<void>()
                                                                  : Error::QueueFull;
}

Result<void> DeviceSession::watch(const std::vector<std::string>& paths) {
  // An answer reaches the first one only, and the second would wait forever.
  std::vector<std::string> once;
  for (const std::string& path : paths) {
    if (std::find(once.begin(), once.end(), path) == once.end()) once.push_back(path);
  }
  // Every Hello must have room for all of them and a confirm.
  if (Result<Bytes> encoded = encode(Hello{true, Seq{}, once}); !encoded) return encoded.error();
  watched_.clear();
  for (std::string& path : once) watched_.push_back(Watched{std::move(path)});
  ask_at_ = 0;
  unknown_after_.reset();
  stalled_ = false;
  return {};
}

// A bridge that runs raises its epoch at most every kRequestLifetimeMs, and once more every
// half an hour. One that starts again goes on above its block of 256 epochs. If it had used
// almost all of them, this doesn't notice.
bool DeviceSession::is_new_bridge(uint64_t now) const {
  if (!confirmed_) return false;
  if (pairing_ && pairing_->trial) return true;  // it knows nothing of a device that it pairs
  const uint64_t steps = (now - confirmed_->at) / kRequestLifetimeMs + 2;
  return bridge_epoch_ < confirmed_->epoch || bridge_epoch_ - confirmed_->epoch > steps;
}

void DeviceSession::poll() {
  hello_due_ = true;
  stalled_ = false;
}

Result<void> DeviceSession::start_pairing() {
  if (pairing_) return {};
  pairing_ = Pairing{};
  Result<void> made = make_pairing_keys(!config_.pairing_code.empty());
  if (!made) pairing_.reset();
  return made;
}

// Requests

DeviceEffects DeviceSession::tick(uint64_t now) {
  DeviceEffects out;
  if (ended_ || save_epoch(out)) return out;
  if (request_ && now >= request_->next_send) {
    if (request_->answered) {
      on_chunks(false);  // the last ones got lost
      request_.reset();
      if (update_) store_gathered(out);
    } else if (request_->type == PacketType::Fetch && request_->sends >= kFetchSends &&
               update_ && (update_->asked.chunks > 1 || update_->asked.ways != 0)) {
      if (update_->asked.ways != 0) {
        on_faster_answer(false);
      } else {
        update_->chunks = 1;  // perhaps none of several gets through, but a single one does
        update_->whole_answers = 0;
      }
      request_.reset();
    } else {
      transmit(now, out);
    }
  }
  if (!request_) start(now, out);
  if (update_ && update_->told && !request_ && !confirm_ && (stalled_ || outbox_.empty())) {
    out.restart = true;
  }
  save_in(out);
  return out;
}

DeviceEffects DeviceSession::receive(ByteView frame, const Mac& from, uint64_t now,
                                     std::optional<int8_t> rssi) {
  DeviceEffects out;
  if (ended_ || save_epoch(out)) return out;
  // From this moment a bridge that rebooted may answer. It can't know whether
  // it used the packet before.
  if (request_ && !request_->answered && now - request_->first_sent >= kRequestLifetimeMs) {
    give_up(now, out);
  }
  if (Result<Header> header = peek_header(frame); header) {
    const std::optional<Link> to = link();
    const bool down = packet_info(header->type).direction == Direction::BridgeToDevice;
    const Result<Packet> mine =
        to && down ? open(to->key, frame) : Result<Packet>(Error::UnknownDevice);
    if (header->type == PacketType::PairResp) {
      on_pair_resp(frame);
    } else if (header->type == PacketType::CodePairResp) {
      on_code_pair_resp(frame);
    } else if (mine) {
      on_answer(*mine, from, now, out);
    } else if (to && relay_) {
      if (rssi) relay_->hear(*header, from, *rssi);
      out.pass_on = relay_->pass_on(frame, from, config_.mac, to->bridge, !relayed_, now);
      if (out.pass_on && !down) set_long_range(*out.pass_on, uses_long_range());
    }
  }
  if (!request_) start(now, out);
  save_in(out);
  return out;
}

// Only boot() leaves something to save between two calls: the new epoch. It
// goes out alone, so that no nonce is used before the epoch is in flash.
bool DeviceSession::save_epoch(DeviceEffects& out) {
  save_in(out);
  return out.save.has_value();
}

void DeviceSession::save_in(DeviceEffects& out) {
  if (unsaved_) out.save = flash_;
  unsaved_ = false;
}

std::optional<DeviceSession::Link> DeviceSession::link() const {
  if (pairing_ && pairing_->trial) return pairing_->trial;
  if (paired()) return Link{flash_.key, flash_.bridge};
  return std::nullopt;
}

void DeviceSession::start(uint64_t now, DeviceEffects& out) {
  if (pairing_ && !pairing_->trial) return seek_bridge(now, out);
  if (!link()) return;
  if (stalled_) {
    if (!config_.listening || now < resume_at_) return;
    stalled_ = false;
    hello_due_ = true;
  }
  if (next_part_) return start_describe(now, out);
  resting_ = config_.listening && reported_at_ && now - *reported_at_ < kMeasurementGapMs &&
             !outbox_.empty() && only_measurements();
  const bool report = !outbox_.empty() && !resting_;
  // They take turns, so that neither can hold up the other.
  const bool hello = wants_hello(now);
  if (report && (hello_was_last_ || !hello)) return start_outbox(now, out);
  if (hello) return start_hello(now, out);
  if (picture_) return start_picture(now, out);
  if (update_ && !update_->storing && !update_->told && now >= update_->ask_at) {
    start_fetch(now, out);
  }
}

void DeviceSession::start_describe(uint64_t now, DeviceEffects& out) {
  Result<std::vector<Bytes>> parts = split_description(description_);
  if (parts) begin(PacketType::Describe, (*parts)[*next_part_], now, out);
}

void DeviceSession::start_outbox(uint64_t now, DeviceEffects& out) {
  if (const Call* call = std::get_if<Call>(&outbox_.front())) {
    Result<Bytes> payload = encode(*call);
    begin(PacketType::Call, payload ? *payload : Bytes(), now, out);
    if (request_) request_->items = 1;
    return;
  }
  Report report;
  size_t size = 1;
  for (const Outgoing& queued : outbox_) {
    const ReportItem* item = std::get_if<ReportItem>(&queued);
    if (!item || size + encoded_size(*item) > kMaxSealedPayload) break;
    size += encoded_size(*item);
    report.items.push_back(*item);
  }
  Result<Bytes> payload = encode(report);
  begin(PacketType::Report, payload ? *payload : Bytes(), now, out);
  if (request_) request_->items = report.items.size();
}

// They can wait for a moment. What a person or an automation waits for can't.
bool DeviceSession::only_measurements() const {
  return std::all_of(outbox_.begin(), outbox_.end(), [this](const Outgoing& queued) {
    const ReportItem* item = std::get_if<ReportItem>(&queued);
    if (!item) return false;
    const EntityKind kind = find_entity(config_.description, item->entity_id)->kind;
    return kind == EntityKind::Sensor || kind == EntityKind::TextSensor;
  });
}

bool DeviceSession::wants_hello(uint64_t now) const {
  if (hello_due_ || confirm_) return true;
  const bool unanswered = std::any_of(watched_.begin(), watched_.end(),
                                      [](const Watched& w) { return !w.answered; });
  if (unanswered && now >= ask_at_) return true;
  if (!config_.listening) return false;
  if (live_log_ && !lines_.empty() && takes_extras_ && !updating() && last_hello_ &&
      now - *last_hello_ >= kLiveLogGapMs) {
    return true;
  }
  return !last_hello_ || now - *last_hello_ >= (nudged_ ? kNudgedHelloGapMs : hello_gap_ms_);
}

// Something that only a Hello can say, and that is worth one more packet. Older bridges refuse it.
bool DeviceSession::has_news() const {
  if (takes_extras_ && (start_ != StartReason::None || has_lines_to_tell())) return true;
  return has_wakes_to_tell();
}

// A device that is always on says them with its next Hello, which is a minute away at most
bool DeviceSession::has_lines_to_tell() const {
  return !config_.listening && !lines_.empty() && !lines_sent_;
}

namespace {

uint16_t line_hash(LogLevel level, std::string_view text) {
  const ByteView bytes(reinterpret_cast<const uint8_t*>(text.data()), text.size());
  const uint16_t hash = description_hash(bytes) ^ static_cast<uint16_t>(level);
  return hash ? hash : 1;
}

}  // namespace

void DeviceSession::set_live_log(bool on) {
  live_log_ = on && config_.listening;
  if (live_log_) return;
  left_out_ = 0;
  for (size_t i = lines_.size(); i-- > 0;) {
    if (lines_[i].level > LogLevel::Warning) drop_line(i);
  }
}

// The Hello on its way can have it. Its answer is only about the ones that stay.
void DeviceSession::drop_line(size_t index) {
  lines_.erase(lines_.begin() + index);
  if (request_ && index < request_->lines) --request_->lines;
}

void DeviceSession::add_log(LogLevel level, std::string_view text, uint64_t now) {
  text = cut(text, kMaxLogText);
  if (text.empty()) return;
  if (live_log_) {
    // Somebody reads along, so every line counts. lines_told() says where some are missing.
    if (left_out_ || lines_.size() >= kMaxLiveLines) {
      ++left_out_;
    } else {
      lines_.push_back({level, std::string(text)});
    }
    return;
  }
  if (level > LogLevel::Warning) return;
  if (config_.listening) {
    const auto old = [&](const ToldLine& told) { return now - told.at >= kSameLineMs; };
    told_lines_.erase(std::remove_if(told_lines_.begin(), told_lines_.end(), old),
                      told_lines_.end());
  }
  const uint16_t hash = line_hash(level, text);
  for (ToldLine& told : told_lines_) {
    if (told.hash != hash) continue;
    told.seen = true;
    return;
  }
  const auto same = [&](const LogLine& line) { return line.level == level && line.text == text; };
  if (std::any_of(lines_.begin(), lines_.end(), same)) return;
  if (lines_.size() >= kMaxLogLines) drop_line(0);
  lines_.push_back({level, std::string(text)});
  // The bridge of a device that hasn't heard an answer yet may be too old for them. The Hello
  // finds that out, and the next one has the lines. Once per wake, or a line about a bridge
  // that doesn't answer would keep the device awake.
  if (paired() && has_lines_to_tell() && !asked_for_lines_) hello_due_ = asked_for_lines_ = true;
}

// The first lines are with the bridge, or with one that is too old to take them
void DeviceSession::lines_told(size_t count, uint64_t now) {
  count = std::min(count, lines_.size());
  const size_t remembers = config_.listening ? kToldLinesAwake : kToldLines;
  for (size_t i = 0; i < count; ++i) {
    if (told_lines_.size() >= remembers) told_lines_.erase(told_lines_.begin());
    told_lines_.push_back({line_hash(lines_[i].level, lines_[i].text), now, true});
  }
  lines_.erase(lines_.begin(), lines_.begin() + count);
  if (left_out_ && lines_.size() < kMaxLiveLines) {
    // Not a warning, which would be in the activity of the device
    const char* what = left_out_ == 1 ? " line left out" : " lines left out";
    lines_.push_back({LogLevel::Info, std::to_string(left_out_) + what});
    left_out_ = 0;
  }
}

bool DeviceSession::has_wakes_to_tell() const {
  return takes_extras_ && !config_.listening && untold_wakes_ >= tell_after_;
}

void DeviceSession::start_hello(uint64_t now, DeviceEffects& out) {
  Hello hello{config_.listening, confirm_, {}};
  const bool round_over = std::all_of(watched_.begin(), watched_.end(),
                                      [](const Watched& w) { return w.answered; });
  if (config_.listening && round_over) {
    for (Watched& w : watched_) w.answered = false;
  }
  // The answer has room for the first ones only. The others are in the Hello
  // because the bridge watches the paths of a listening device's last Hello.
  for (const Watched& w : watched_) {
    if (!w.answered) hello.paths.push_back(w.path);
  }
  for (const Watched& w : watched_) {
    if (w.answered && config_.listening) hello.paths.push_back(w.path);
  }
  Result<Bytes> payload = encode(hello);
  // Nothing else says that an ESP8266 is a relay before a device needs it
  if (relay_ && takes_extras_ && payload && payload->size() + kIsRelaySize <= kMaxSealedPayload) {
    hello.is_relay = true;
    payload = encode(hello);
  }
  // The reason for the start comes before the rest that a relay adds, which takes the room that is left
  bool tells_start = false;
  if (takes_extras_ && start_ != StartReason::None) {
    if (payload && payload->size() + kStartSize <= kMaxSealedPayload) {
      hello.start = start_;
      payload = encode(hello);
      tells_start = true;
    } else {
      start_ = StartReason::None;  // no room next to the paths, and not worth a Hello after each answer
    }
  }
  // Then its warnings and errors. A relay says one at a time, because its signals need the room.
  size_t lines = 0;
  for (const LogLine& line : lines_) {
    if (!takes_extras_ || !payload || (relay_ && lines == 1 && !live_log_)) break;
    const size_t room = kMaxSealedPayload - payload->size();
    // Somebody who reads along gets a line as a whole, with the next Hello if need be
    const bool whole = live_log_ && lines > 0;
    const size_t least = whole ? line.text.size() : std::min(line.text.size(), kMaxLogText / 2);
    if (room < kLogLineSize + least) break;
    hello.lines.push_back({line.level, std::string(cut(line.text, room - kLogLineSize))});
    payload = encode(hello);
    ++lines;
  }
  if (takes_extras_ && !lines_.empty()) {
    lines_sent_ = true;
    // No room next to the paths. Without it, a Hello would follow each answer.
    if (lines == 0 && payload) lines_.erase(lines_.begin());
  }
  // Few devices need two relays, so they come first
  if (relay_ && takes_extras_ && payload) {
    size_t room = kMaxSealedPayload - payload->size();
    if (config_.takes_long_frames && room >= kPassesLongSize) {
      hello.passes_long_frames = true;
      room -= kPassesLongSize;
    }
    hello.first_relays = relay_->take_first_relays(room / kFirstRelaySize);
    payload = encode(hello);
  }
  if (relay_ && wants_signals_ && payload && payload->size() < kMaxSealedPayload) {
    const size_t room = kMaxSealedPayload - payload->size() - 1;
    hello.signals = relay_->take_signals(room / kSignalSize);
    payload = encode(hello);
  }
  if (has_wakes_to_tell()) {
    if (payload && payload->size() + kWakesSize <= kMaxSealedPayload) {
      hello.wakes = wakes_;
      payload = encode(hello);
    }
    // These are totals, so the next Hello makes up for one that gets lost
    untold_wakes_ = 0;
    tell_after_ = std::min<uint8_t>(2 * tell_after_, kMaxUntoldWakes);
  }
  hello_due_ = false;
  nudged_ = false;
  last_hello_ = now;
  if (!unknown_after_) unknown_after_ = now + kUnknownStateMs;
  begin(PacketType::Hello, payload ? *payload : Bytes(), now, out);
  if (request_) {
    request_->asked = std::move(hello.paths);
    request_->tells_start = tells_start && payload;
    request_->lines = payload ? lines : 0;
  }
}

void DeviceSession::start_picture(uint64_t now, DeviceEffects& out) {
  Piece piece = picture_->next;
  const uint8_t* from = picture_->data.get() + piece.offset;
  piece.data.assign(from, from + std::min<size_t>(kPictureChunk, piece.size - piece.offset));
  Result<Bytes> payload = encode(piece);
  begin(PacketType::Picture, payload ? *payload : Bytes(), now, out);
}

void DeviceSession::start_fetch(uint64_t now, DeviceEffects& out) {
  Fetch fetch;
  if (update_->result) {
    fetch = *update_->result;
  } else if (update_->manifest) {
    const uint32_t received = update_->received;
    uint32_t left = kFirmwareBlock - received % kFirmwareBlock;
    if (!update_->later.empty()) left = std::min(left, update_->later.begin()->first - received);
    uint8_t ways = can_be_faster() && !uses_long_range() ? update_->ways : 0;
    uint32_t chunks = std::min<uint32_t>(update_->chunks, left / kFirmwareChunk);
    // Through a relay, only for a whole block, because the bridge may have to send short ones
    if (left < (relayed_ ? kFirmwareBlock : kLongFirmwareChunk)) ways &= ~kLongChunks;
    if (ways & kLongChunks) chunks = left / kLongFirmwareChunk;
    fetch = Fetch{FetchStep::Data, update_->manifest->build, received,
                  static_cast<uint8_t>(chunks), ways};
  }
  update_->asked = fetch;
  update_->came = 0;
  update_->last_came = false;
  begin(PacketType::Fetch, encode(fetch), now, out);
  if (fetch.step == FetchStep::Data && update_ && update_->first_ask == 0 && request_) {
    update_->first_ask = request_->counter;
  }
}

void DeviceSession::begin(PacketType type, ByteView payload, uint64_t now, DeviceEffects& out) {
  Result<Seq> seq = seq_.next();
  Result<Bytes> frame =
      seq ? seal(link()->key,
                 Header{type, config_.mac, *seq, bridge_epoch_, description_hash(description_),
                        kTtl},
                 payload)
          : seq.error();
  if (!frame) return give_up(now, out);
  hello_was_last_ = type == PacketType::Hello;
  request_ = Request{type, seq->counter, std::move(*frame), now, now, 0, 0, {}};
  transmit(now, out);
}

std::optional<DeviceSession::Attempt> DeviceSession::attempt(size_t sends) const {
  const bool usual = prefers_low_power();
  const bool far = uses_long_range();
  if (sends < kKnownChannelSends) {
    // Not with a Fetch, whose answer can be too long for that mode
    const bool looks = config_.long_range && sends == 0 && normal_answers_ > kNormalAnswers &&
                       request_->type != PacketType::Fetch;
    return Attempt{flash_.channel, kKnownChannelWaitsMs[sends], usual, far || looks};
  }
  if (searches_to_skip_ > 0) return std::nullopt;
  sends -= kKnownChannelSends;
  if (config_.can_lower_power) {
    if (sends < kKnownChannelSends) {
      return Attempt{flash_.channel, kKnownChannelWaitsMs[sends], !usual, far};
    }
    sends -= kKnownChannelSends;
  }
  if (config_.long_range) {
    if (sends < kKnownChannelSends) {
      return Attempt{flash_.channel, kKnownChannelWaitsMs[sends], usual, !far};
    }
    sends -= kKnownChannelSends;
  }
  size_t round = 0;
  if (heard_at_ && request_->first_sent - *heard_at_ < kHeardLatelyMs) {
    if (sends < kPatientSends) return Attempt{flash_.channel, kPatientWaitMs, usual, far};
    sends -= kPatientSends;
    round = 1;
  }
  const size_t searched = sends / kSearchSends;
  round += searched / std::size(kChannels);
  if (round >= kSearchRounds) return std::nullopt;
  // The first search is for a bridge that moved to another channel. After that, it may be
  // the power too. With Long Range mode, there is only time for the other mode.
  const bool other_mode = config_.long_range && round % 2 == 1;
  const bool other_power = config_.can_lower_power && !config_.long_range &&
                           failed_searches_ > 0 && round % 2 == 1;
  return Attempt{kChannels[searched % std::size(kChannels)], kSearchWaitMs, usual != other_power,
                 far != other_mode};
}

bool DeviceSession::prefers_low_power() const {
  return config_.can_lower_power && low_power_wins_ >= kLowPowerWins;
}

// Call it when the bridge has answered. Low power costs range, so it has to win several
// times: when it is heard on the same channel, right after full power was not. Any quick
// answer at full power counts against it.
void DeviceSession::compare_powers() {
  const size_t sends = request_->sends;
  if (radio_low_) {
    const bool won = sends > kKnownChannelSends && sends <= kOtherPowerEnds;
    if (won && !prefers_low_power()) ++low_power_wins_;
  } else if (low_power_wins_ > 0 && (prefers_low_power() || sends <= kKnownChannelSends / 2)) {
    --low_power_wins_;
  }
}

// A relay can only pick up broadcasts, so they go first if the device needs one. The data of
// a firmware takes the air many times, so there only the last answer counts.
bool DeviceSession::starts_with_broadcast() const {
  return request_->type == PacketType::Fetch ? relayed_ : relay_first_ > 0;
}

// Call it when the bridge has answered. With a weak signal, some answers come from the bridge
// itself although the next packet needs the relay again. A broadcast can take both ways, so
// the device goes on with it until the bridge alone is good enough, or the relay is no help.
void DeviceSession::learn_way() {
  if (relayed_) {
    relay_first_ = kDirectAnswers;
  } else if (request_->type != PacketType::Fetch && relay_first_ > 0) {
    relay_first_ = request_->sends > 1 ? 0 : relay_first_ - 1;
  }
}

// Call it when the bridge has answered. The bridge and relays answer in the mode of the packet, so
// the device stays in the one that works. An older bridge, or one where Long Range mode is off,
// hears only the normal one. The device tries now and then if that has changed.
void DeviceSession::learn_mode(bool long_range) {
  if (!config_.long_range) return;
  if (long_range) {
    normal_answers_ = 0;
  } else if (++normal_answers_ > kNormalAnswers + 1) {
    normal_answers_ = 1;
  }
}

void DeviceSession::transmit(uint64_t now, DeviceEffects& out) {
  const std::optional<Attempt> next = attempt(request_->sends);
  if (!next || now - request_->first_sent >= kRequestLifetimeMs) return give_up(now, out);
  tune(next->channel, next->low_power, out);
  bool broadcast = request_->sends % 2 == (starts_with_broadcast() ? 0 : 1);
  if (request_->type == PacketType::Fetch && relayed_) {
    broadcast = request_->sends % 4 != 3;  // the bridge can hear those too, if at all
  } else if (request_->type == PacketType::Fetch && update_ && update_->asked.ways != 0) {
    // Not for a faster way without a relay. But a few show the bridge which relays there are.
    broadcast = request_->sends == 0 && request_->counter % kFetchesPerBroadcast == 0;
  }
  set_tries(request_->frame, request_->sends);
  out.send = Frame{broadcast ? kBroadcast : link()->bridge, request_->frame};
  set_long_range(*out.send, next->long_range);
  request_->next_send = now + next->wait_ms;
  if (request_->type == PacketType::Fetch && update_) {
    const uint32_t least = relayed_ ? kRelayedAnswerMs : next->wait_ms;
    request_->next_send = now + std::max(least, wait_for_chunk());
    update_->came_at = now;
  }
  if (request_->sends++ > 0 && request_->type == PacketType::Fetch && update_) {
    ++update_->report.lost;
  }
}

void DeviceSession::tune(uint8_t channel, bool low_power, DeviceEffects& out) {
  if (channel != radio_channel_) out.channel = channel;
  if (low_power != radio_low_) out.low_power = low_power;
  radio_channel_ = channel;
  radio_low_ = low_power;
}

// After a power cut, all devices look for the bridge at the same time, and then they would also
// try again at the same time.
uint32_t DeviceSession::spread(uint64_t now, uint32_t most) const {
  uint32_t mix = static_cast<uint32_t>(now) * 2654435761u;
  for (const uint8_t byte : config_.mac) mix = (mix ^ byte) * 16777619u;
  return (mix >> 8) % most;
}

void DeviceSession::give_up(uint64_t now, DeviceEffects& out) {
  // With fewer, the device was only too busy to send
  if (request_ && request_->sends >= kKnownChannelSends) connected_ = false;
  release();
  wants_signals_ = takes_extras_ = false;  // an older bridge may have taken over
  unused_answers_ = 0;
  if (next_part_) next_part_ = 0;
  if (pairing_ && pairing_->trial) {
    pairing_->trial.reset();
    next_part_.reset();
    return;
  }
  outbox_.erase(std::remove_if(outbox_.begin(), outbox_.end(),
                               [this](const Outgoing& item) { return is_event(item); }),
                outbox_.end());
  picture_.reset();
  hello_due_ = false;
  nudged_ = false;
  if (!config_.listening) watched_.clear();
  stop_update();

  if (searches_to_skip_ > 0) {
    --searches_to_skip_;
  } else {
    failed_searches_ = std::min<uint8_t>(failed_searches_ + 1, kMaxFailedSearches);
    // A listening device waits longer before it tries again instead.
    if (!config_.listening) searches_to_skip_ = static_cast<uint8_t>((1 << failed_searches_) - 1);
  }
  heard_at_.reset();
  stalled_ = true;
  const bool hurries = unfinished_ && failed_searches_ == 1;
  const uint32_t pause = hurries ? kUpdateRetryMs : kFirstRetryMs << failed_searches_;
  resume_at_ = now + pause + spread(now, pause / 2);
  out.notice = Notice::GaveUp;
}

// A firmware that is ready starts, whether the bridge knows of it or not.
void DeviceSession::stop_update() {
  if (update_ && update_->result && update_->result->step == FetchStep::Done) {
    update_->told = true;
    return;
  }
  if (update_ && update_->manifest && !update_->result) unfinished_ = std::move(update_);
  update_.reset();
}

// The part of the firmware that the device already has is still in its flash, so it only
// needs the rest.
void DeviceSession::continue_update() {
  const std::unique_ptr<Update> before = std::move(unfinished_);
  if (!before || before->manifest->build != update_->manifest->build ||
      before->manifest->sha256 != update_->manifest->sha256) {
    return;
  }
  update_->received = before->received;
  update_->gathered = std::move(before->gathered);
  update_->hash = std::move(before->hash);
  update_->report = before->report;
}

// Ends the request without its answer. Its items go out again unless
// give_up() drops them. A value that a newer one replaced meanwhile doesn't.
void DeviceSession::release() {
  if (!request_) return;
  if (request_->type == PacketType::Hello) hello_due_ = true;
  request_.reset();
  for (size_t i = 0; i < outbox_.size();) {
    const ReportItem* item = std::get_if<ReportItem>(&outbox_[i]);
    const bool replaced =
        item && !is_event(outbox_[i]) &&
        std::any_of(outbox_.begin() + i + 1, outbox_.end(), [&](const Outgoing& later) {
          const ReportItem* newer = std::get_if<ReportItem>(&later);
          return newer && newer->entity_id == item->entity_id;
        });
    if (replaced) {
      outbox_.erase(outbox_.begin() + i);
    } else {
      ++i;
    }
  }
}

bool DeviceSession::is_event(const Outgoing& queued) const {
  const ReportItem* item = std::get_if<ReportItem>(&queued);
  if (!item) return true;
  return happens_once(find_entity(config_.description, item->entity_id)->kind);
}

// Answers

void DeviceSession::on_answer(const Packet& packet, const Mac& sender, uint64_t now,
                              DeviceEffects& out) {
  if (packet.header.peer_epoch != flash_.epoch) return;
  Result<Ack> ack = read_ack(packet);
  if (!ack) return;
  if (ack->nudge) {
    if (config_.listening) {
      nudged_ = true;
      stalled_ = false;
    }
    return;
  }
  if (!request_ || ack->in_reply_to != request_->counter) {
    return on_late_block(packet, ack->in_reply_to, now, out);
  }
  if (request_->answered) {
    on_fetch_answer(packet, now, out);
    if (!request_->answered) request_.reset();
    return;
  }

  reached_bridge_ = true;
  heard_at_ = now;
  connected_ = !ack->forgotten;
  if (ack->forgotten) return be_forgotten(out);
  bridge_epoch_ = packet.header.seq.epoch;
  if (const bool relayed = sender != packet.header.origin; relayed_ != relayed) {
    relayed_ = relayed;
    restart_ways();  // what got through on the other path says nothing about this one
  }
  wants_signals_ = ack->wants_signals;
  takes_extras_ = ack->takes_extras;
  if (flash_.channel != radio_channel_) {
    flash_.channel = radio_channel_;
    unsaved_ = true;
  }
  // Only the bridge has the key, but a new bridge that restored a backup has
  // another address. It hears our broadcasts.
  const Mac& bridge = packet.header.origin;
  if (const bool trial = pairing_ && pairing_->trial; !trial && bridge != flash_.bridge) {
    flash_.bridge = bridge;
    unsaved_ = true;
  }
  failed_searches_ = 0;
  searches_to_skip_ = 0;
  learn_way();
  compare_powers();
  learn_mode(packet.header.long_range);

  if (ack->resync || ack->describe_again) {
    if (++unused_answers_ > kMaxUnusedAnswers) return give_up(now, out);
    if (ack->describe_again || next_part_) next_part_ = 0;
    release();
    return;
  }
  unused_answers_ = 0;
  out.new_bridge = is_new_bridge(now);
  confirmed_ = Confirmed{bridge_epoch_, now};
  if (pairing_ && pairing_->trial) {
    flash_.key = pairing_->trial->key;
    flash_.bridge = pairing_->trial->bridge;
    flash_.paired = 1;
    flash_.applied = {};
    unsaved_ = true;
    pairing_.reset();
    out.notice = Notice::Paired;
  }

  if (request_->type == PacketType::Hello) {
    if (request_->tells_start) start_ = StartReason::None;
    lines_told(takes_extras_ ? request_->lines : lines_.size(), now);
    on_hello_answer(packet, now, out);
  } else {
    hello_due_ = hello_due_ || ack->commands_waiting;
  }
  if (request_->type == PacketType::Fetch) {
    on_fetch_answer(packet, now, out);
    if (request_->answered) return;
  } else if (ack->update_waiting && config_.update_key && !update_) {
    update_ = std::make_unique<Update>();
  }
  if (request_->type == PacketType::Describe) {
    Result<std::vector<Bytes>> parts = split_description(description_);
    if (!parts || ++*next_part_ >= parts->size()) next_part_.reset();
  }
  if (request_->type == PacketType::Picture) {
    picture_->next.offset += kPictureChunk;
    if (picture_->next.offset >= picture_->next.size) picture_.reset();
  }
  if (request_->type == PacketType::Report) reported_at_ = now;
  hello_due_ = hello_due_ || has_news();
  outbox_.erase(outbox_.begin(), outbox_.begin() + request_->items);
  request_.reset();
}

// Only the bridge has the key, and the answer names this very request, so nobody
// else can cause this. A pairing that has begun goes on.
void DeviceSession::be_forgotten(DeviceEffects& out) {
  if (pairing_ && pairing_->trial) return;
  flash_.key = {};
  flash_.bridge = {};
  flash_.paired = 0;
  flash_.applied = {};
  unsaved_ = true;
  bridge_epoch_ = 0;
  release();
  outbox_.erase(std::remove_if(outbox_.begin(), outbox_.end(),
                               [this](const Outgoing& item) { return is_event(item); }),
                outbox_.end());
  picture_.reset();
  next_part_.reset();
  confirm_.reset();
  hello_due_ = false;
  nudged_ = false;
  stop_update();
  out.notice = Notice::Forgotten;
}

void DeviceSession::on_hello_answer(const Packet& packet, uint64_t now, DeviceEffects& out) {
  confirm_.reset();
  if (packet.header.type == PacketType::Set) {
    Result<Set> set = decode_set(packet.payload);
    if (!set) return;
    confirm_ = set->batch;
    if (set->batch == flash_.applied) return;
    flash_.applied = set->batch;
    unsaved_ = true;
    for (ReportItem& command : set->items) {
      if (!check_item(config_.description, command)) continue;
      if (const Part* part = std::get_if<Part>(&command.value)) {
        std::optional<Part> whole = parts_.add(command.entity_id, *part);
        if (!whole) continue;
        command.value = std::move(*whole);
      }
      out.commands.push_back(std::move(command));
    }
    return;
  }
  Result<State> state = decode_state(packet.payload);
  on_states(state ? state->values : std::vector<std::optional<std::string>>(), now, out);
}

void DeviceSession::on_states(const std::vector<std::optional<std::string>>& values, uint64_t now,
                              DeviceEffects& out) {
  const std::vector<std::string>& asked = request_->asked;
  const bool cut_short = !values.empty() && values.size() < asked.size();
  const bool waited = unknown_after_ && now >= *unknown_after_;
  for (size_t i = 0; i < (cut_short ? values.size() : asked.size()); ++i) {
    const std::optional<std::string> value = i < values.size() ? values[i] : std::nullopt;
    auto w = std::find_if(watched_.begin(), watched_.end(),
                          [&](const Watched& watched) { return watched.path == asked[i]; });
    if (w == watched_.end() || (!value && !waited && !w->settled)) continue;
    if (value || !w->settled) out.states.push_back(StateValue{asked[i], value});
    w->answered = true;
    w->settled = true;
  }
  ask_at_ = cut_short ? now : now + kAskAgainMs;
}

// Updates

// Leaves the request answered if more of the answer is on its way.
void DeviceSession::on_fetch_answer(const Packet& packet, uint64_t now, DeviceEffects& out) {
  request_->answered = false;
  if (!update_) return;
  if (update_->asked.step == FetchStep::Done) {
    update_->told = true;
    return;
  }
  if (update_->asked.step == FetchStep::Failed) {
    update_.reset();
    return;
  }
  if (update_->result) return;  // the last part could not be stored, which goes out next
  if (packet.header.type != PacketType::Block) {
    stop_update();  // the user changed their mind, or another device goes first
    return;
  }
  Result<Block> block = decode_block(packet.payload);
  std::optional<UpdateProblem> problem;
  if (block && block->data.empty()) {
    if (!update_->waits_since) update_->waits_since = now;
    update_->ask_at = now + kBlockWaitMs;
    if (now - *update_->waits_since < kBlockLostMs) return;
    problem = UpdateProblem::Incomplete;
  } else if (!update_->manifest) {
    problem = on_manifest(block ? ByteView(block->data) : ByteView());
    if (!problem) {
      const auto chunks = static_cast<uint8_t>(block->offset);
      update_->max_chunks = std::clamp<uint8_t>(chunks, 1, kMaxChunksPerFetch);
      update_->chunks = update_->max_chunks;
      update_->offered = block->offset >> 8 & kAllWays;
      update_->relays_can = block->offset >> 8 & kThroughRelay;
      if (!config_.takes_long_frames) update_->offered &= ~kLongChunks;
      update_->ways = update_->offered;
      update_->answers_to_retry = kAnswersToRetry;
      continue_update();
    }
  } else if (const uint32_t end = asked_until();
             !block || block->offset < update_->asked.value || block->offset >= end) {
    problem = UpdateProblem::WrongContent;
  } else {
    note_pace(now);
    ++update_->came;
    update_->last_came = block->offset + block->data.size() >= end;
    problem = take_block(std::move(*block));
    const bool all_came = update_->received >= end;
    // One that got lost is the start of the next Fetch
    request_->answered = !problem && !all_came && !update_->last_came;
    request_->next_send = now + wait_for_chunk();
    if (!request_->answered) on_chunks(all_came);
    if (!problem && (config_.hears_while_storing || !request_->answered)) store_gathered(out);
  }
  if (update_->waits_since) {
    update_->report.waiting_ms += static_cast<uint32_t>(now - *update_->waits_since);
    update_->waits_since.reset();
  }
  if (problem) update_failed(*problem);
}

uint32_t DeviceSession::asked_until() const {
  const Fetch& asked = update_->asked;
  const uint32_t chunk = asked.ways & kLongChunks ? kLongFirmwareChunk : kFirmwareChunk;
  return std::min(asked.value + asked.chunks * chunk, update_->manifest->size);
}

// Puts the data in order. A Block after one that got lost waits for that one.
std::optional<UpdateProblem> DeviceSession::take_block(Block block) {
  std::map<uint32_t, Bytes>& later = update_->later;
  if (block.offset > update_->received) {
    if (block.offset - update_->received < kFirmwareBlock) {
      later.emplace(block.offset, std::move(block.data));
    }
    return std::nullopt;
  }
  if (block.offset < update_->received) return std::nullopt;  // a copy
  std::optional<UpdateProblem> problem = on_firmware(block.data);
  while (!problem && !later.empty() && later.begin()->first <= update_->received) {
    const auto next = later.begin();
    if (next->first == update_->received) problem = on_firmware(next->second);
    later.erase(next);
  }
  return problem;
}

// The answer to an earlier Fetch, which came after the device had asked again. It has data that
// the device would else wait for once more.
void DeviceSession::on_late_block(const Packet& packet, uint32_t in_reply_to, uint64_t now,
                                  DeviceEffects& out) {
  if (packet.header.type != PacketType::Block || !update_ || !update_->manifest ||
      update_->result || update_->first_ask == 0 || in_reply_to < update_->first_ask ||
      (request_ && request_->type != PacketType::Fetch)) {
    return;
  }
  Result<Block> block = decode_block(packet.payload);
  if (!block || block->data.empty()) return;
  note_pace(now);
  if (const std::optional<UpdateProblem> problem = take_block(std::move(*block))) {
    request_.reset();
    return update_failed(*problem);
  }
  if (request_ && update_->received >= asked_until()) request_.reset();
  if (config_.hears_while_storing || !request_) store_gathered(out);
}

// The longest time between two Blocks. It soon forgets one that was slow only once. If the
// device asked again too early, the bridge would send the same data twice, and that takes the
// most time where the signal is worst.
void DeviceSession::note_pace(uint64_t now) {
  const auto gap = static_cast<uint32_t>(now - update_->came_at);
  update_->came_at = now;
  update_->pace_ms = std::max(gap, update_->pace_ms * 7 / 8);
}

uint32_t DeviceSession::wait_for_chunk() const {
  return std::clamp(kPacesToWait * update_->pace_ms, kNextChunkMs, kMaxChunkMs);
}

// Not every device and relay can take so many frames in a row. With one chunk per Fetch, an
// update is as slow as with an older bridge, but gets through.
void DeviceSession::on_chunks(bool all_came) {
  if (!update_) return;
  if (!all_came) ++update_->report.lost;
  if (update_->asked.ways != 0) on_faster_answer(all_came);
  if (all_came) retry_faster();
  if (update_->asked.ways & kLongChunks) return;
  if (!all_came) {
    // If only the end is missing, that were too many. A gap is only bad luck.
    if (!update_->last_came) update_->chunks = std::clamp<uint8_t>(update_->came, 1, update_->chunks);
    update_->whole_answers = 0;
  } else if (update_->chunks < update_->max_chunks && ++update_->whole_answers >= kWholeAnswers) {
    ++update_->chunks;
    update_->whole_answers = 0;
  }
}

// The higher rate reaches less far, and a long frame gets lost more easily. After too much
// trouble, first the rate goes back to normal and then the length. That may only be a bad
// moment, so retry_faster() ends it.
void DeviceSession::on_faster_answer(bool all_came) {
  uint8_t& trouble = update_->trouble;
  if (all_came) {
    if (trouble > 0) --trouble;
  } else if ((trouble += kLostAnswerTrouble) > kMaxTrouble) {
    // The first time, each way gets a full chance. Later, two losses are enough.
    trouble = update_->answers_to_retry > kAnswersToRetry ? kMaxTrouble - kLostAnswerTrouble : 0;
    // Not each relay can pass on long frames, but they can all be fast on the way to it
    const uint8_t first = relayed_ ? kLongChunks : kFastRate;
    update_->ways &= update_->ways & first ? ~first : 0;
    update_->whole_since = 0;
  }
}

bool DeviceSession::can_be_faster() const { return !relayed_ || update_->relays_can; }

void DeviceSession::restart_ways() {
  if (!update_ || !update_->relays_can) return;
  update_->ways = update_->offered;
  update_->trouble = 0;
  update_->whole_since = 0;
  update_->answers_to_retry = kAnswersToRetry;
}

void DeviceSession::retry_faster() {
  if (!can_be_faster() || update_->ways == update_->offered) return;
  if (++update_->whole_since < update_->answers_to_retry) return;
  update_->answers_to_retry *= 2;
  update_->whole_since = 0;
  update_->ways = update_->offered;
  update_->trouble = kMaxTrouble - kLostAnswerTrouble;
}

std::optional<UpdateProblem> DeviceSession::on_manifest(ByteView encoded) {
  Result<Manifest> manifest = decode_manifest(encoded);
  if (!manifest) return UpdateProblem::BadManifest;
  if (manifest->product != config_.description.product) return UpdateProblem::WrongProduct;
  // An old firmware is authentic too, but its faults may be known by now.
  if (manifest->build <= config_.description.build) return UpdateProblem::NotNewer;
  if (!is_authentic(*manifest, *config_.update_key)) return UpdateProblem::BadSignature;
  update_->manifest = std::move(*manifest);
  return std::nullopt;
}

std::optional<UpdateProblem> DeviceSession::on_firmware(ByteView data) {
  const uint32_t size = update_->manifest->size;
  if (data.size() > size - update_->received) return UpdateProblem::WrongContent;
  update_->hash.add(data);
  update_->received += static_cast<uint32_t>(data.size());
  update_->gathered.insert(update_->gathered.end(), data.begin(), data.end());
  if (update_->received < size) return std::nullopt;
  const Result<Digest> hash = update_->hash.finish();
  if (!hash || *hash != update_->manifest->sha256) return UpdateProblem::WrongContent;
  return std::nullopt;
}

void DeviceSession::store_gathered(DeviceEffects& out) {
  if (update_->gathered.empty()) return;
  const uint32_t size = update_->manifest->size;
  const auto offset = static_cast<uint32_t>(update_->received - update_->gathered.size());
  const bool last = update_->received == size;
  out.firmware = FirmwarePart{offset, size, std::exchange(update_->gathered, {}), last};
  update_->storing = last || !config_.hears_while_storing;
}

void DeviceSession::part_stored(uint32_t took_ms) {
  if (!update_) return;
  update_->report.storing_ms += took_ms;
  // The answers wait in the radio, and an ESP8266 hands them over only after this
  if (request_) request_->next_send += took_ms;
  if (!update_->storing) return;
  update_->storing = false;
  if (update_->received < update_->manifest->size) return;
  update_->result = Fetch{FetchStep::Done, update_->manifest->build, pack(update_->report)};
}

void DeviceSession::update_failed(UpdateProblem problem) {
  if (!update_) return;
  update_->storing = false;
  update_->result = Fetch{FetchStep::Failed, update_->manifest ? update_->manifest->build : 0,
                          static_cast<uint32_t>(problem)};
}

// Pairing

Result<void> DeviceSession::make_pairing_keys(bool with_code) {
  Pairing& p = *pairing_;
  std::optional<KeyPair>& keys = with_code ? p.code_keys : p.keys;
  if (keys) return {};
  if (with_code) {
    // Any random bytes will do, and a private key is some
    Result<PrivateKey> random = generate_private_key();
    if (!random) return random.error();
    std::copy_n(random->begin(), p.session.size(), p.session.begin());
  }
  Result<KeyPair> made = with_code ? code_key_pair(config_.pairing_code, p.session, config_.mac)
                                   : generate_key_pair();
  if (!made) return made.error();
  keys = *made;
  return {};
}

Result<void> DeviceSession::make_pairing_frame(bool with_code) {
  Pairing& p = *pairing_;
  Bytes& frame = with_code ? p.code_frame : p.frame;
  if (!frame.empty()) return {};
  if (Result<void> made = make_pairing_keys(with_code); !made) return made;
  Result<Seq> seq = seq_.next();
  if (!seq) return seq.error();
  const CodeSupport support =
      config_.pairing_code.empty() ? CodeSupport::NoCode : CodeSupport::HasCode;
  const Header header{with_code ? PacketType::CodePairReq : PacketType::PairReq, config_.mac, *seq,
                      with_code ? 0 : static_cast<uint32_t>(support),
                      description_hash(description_), kTtl};
  Result<Bytes> made =
      with_code ? frame_plain(header, encode(CodePairReq{p.session, p.code_keys->public_key}))
                : frame_plain(header, p.keys->public_key);
  if (!made) return made.error();
  frame = std::move(*made);
  return {};
}

void DeviceSession::seek_bridge(uint64_t now, DeviceEffects& out) {
  Pairing& p = *pairing_;
  if (p.deadline == 0) p.deadline = now + kPairingMs;
  // The powers take turns, a round of all channels each. So do the two requests of a
  // device with a code, because an older bridge knows only the PairReq.
  const size_t round = p.sends / std::size(kChannels);
  const size_t powers = config_.can_lower_power ? 2 : 1;
  const bool low_power = round % powers == 1;
  const bool has_code = !config_.pairing_code.empty();
  const bool with_code = has_code && round / powers % 2 == 0;
  if (now >= p.deadline || (has_code && p.wrong_codes >= kMaxWrongCodes) ||
      !make_pairing_frame(with_code)) {
    out.notice = p.wrong_codes > 0 ? Notice::WrongPairingCode : Notice::PairingFailed;
    pairing_.reset();
    bridge_epoch_ = 0;
    return;
  }
  if (now < p.next_send) return;
  Bytes& frame = with_code ? p.code_frame : p.frame;
  tune(kChannels[p.sends % std::size(kChannels)], low_power, out);
  mark_low_power(frame, low_power);
  out.send = Frame{kBroadcast, frame};
  p.next_send = now + kPairReqWaitMs;
  ++p.sends;
}

void DeviceSession::on_pair_resp(ByteView frame) {
  if (!pairing_ || pairing_->trial || !pairing_->keys) return;
  Result<Packet> packet = open_plain(frame);
  if (!packet) return;
  Result<PairResp> response = decode_pair_resp(packet->payload);
  if (!response || response->device != pairing_->keys->public_key) return;
  Result<SharedSecret> shared = shared_secret(pairing_->keys->private_key, response->bridge);
  if (!shared) return;
  const Mac& bridge = packet->header.origin;
  Result<PairingResult> result =
      derive_pairing(*shared, PairingTranscript{response->device, response->bridge, config_.mac,
                                                bridge, config_.pairing_code});
  if (!result) return;
  if (!same_confirm(result->confirm, response->confirm)) return on_wrong_code();
  try_key(Link{result->key, bridge});
}

void DeviceSession::on_code_pair_resp(ByteView frame) {
  if (!pairing_ || pairing_->trial || !pairing_->code_keys) return;
  Result<Packet> packet = open_plain(frame);
  if (!packet) return;
  Result<CodePairResp> response = decode_code_pair_resp(packet->payload);
  if (!response || response->device != pairing_->code_keys->public_key) return;
  Result<SharedSecret> shared = shared_secret(pairing_->code_keys->private_key, response->bridge);
  if (!shared) return;
  const Mac& bridge = packet->header.origin;
  Result<CodePairingResult> result = derive_code_pairing(
      *shared, CodePairReq{pairing_->session, response->device}, response->bridge, bridge);
  if (!result) return;
  if (!same_confirm(result->confirm, response->confirm)) return on_wrong_code();
  try_key(Link{result->key, bridge});
}

// Whoever answered has tried a code. New keys make each answer count once, and CPace
// needs them for each exchange.
void DeviceSession::on_wrong_code() {
  ++pairing_->wrong_codes;
  if (config_.pairing_code.empty()) return;  // nothing to find out
  pairing_->keys.reset();
  pairing_->frame.clear();
  pairing_->code_keys.reset();
  pairing_->code_frame.clear();
}

void DeviceSession::try_key(const Link& link) {
  // The epoch in a plain header is not authenticated. A wrong one would make
  // packets that a later boot of the bridge accepts as a replay.
  bridge_epoch_ = 0;
  relayed_ = false;
  relay_first_ = 0;
  // Pairing is in the normal mode. Now the first packet looks if the bridge hears the other one
  normal_answers_ = kNormalAnswers + 1;
  // A bridge is near, even if the last search found none. It may hear only one of the powers.
  stalled_ = false;
  searches_to_skip_ = 0;
  confirm_.reset();
  flash_.channel = radio_channel_;
  next_part_ = 0;
  pairing_->trial = link;
}

}  // namespace e2m
