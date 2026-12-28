#include "espnow2mqtt/device_driver.h"

#include <algorithm>
#include <memory>
#include <utility>

#include "espnow2mqtt/attributes.h"
#include "espnow2mqtt/base64.h"
#include "espnow2mqtt/date_time.h"

namespace e2m {
namespace {

constexpr size_t kFramesPerLoop = 8;
// For a new firmware to reach the bridge. After that, the old one comes back.
constexpr uint32_t kTrialMs = 5 * 60 * 1000;

bool is_control(EntityKind kind) {
  return kind == EntityKind::Number || kind == EntityKind::Switch || kind == EntityKind::Select ||
         kind == EntityKind::Button || kind == EntityKind::Text || is_date_or_time(kind) ||
         kind == EntityKind::InfraredEmitter || kind == EntityKind::RadioTransmitter ||
         kind == EntityKind::AlarmPanel ||
         // It controls nothing, but the bridge has to hear of the device now and then
         kind == EntityKind::Notify || kind == EntityKind::Presence || has_attributes(kind) ||
         kind == EntityKind::Action;
}

// A broker can lose what it retained, such as at a restart without persistence. A lamp that
// nobody switches would stay unknown in Home Assistant.
constexpr uint32_t kRepeatMs = 60 * 60 * 1000;
// Then the live log ends by itself
constexpr uint64_t kLiveLogMs = 10 * 60 * 1000;
// How long a device that sleeps waits after a start that failed because its flash or its
// radio didn't work, by how many there were in a row. A fault that goes away costs a few
// seconds. One that stays would otherwise keep the chip awake until the battery is empty.
constexpr uint64_t kFailedStartPauseMs[] = {1000, 1000, 1000, 60 * 1000, 10 * 60 * 1000, 60 * 60 * 1000};
// A chip without RTC memory can't count them.
constexpr uint64_t kUncountedPauseMs = 60 * 1000;

// Home Assistant knows an expiry time only for these.
bool can_expire(EntityKind kind) {
  return kind == EntityKind::Sensor || kind == EntityKind::BinarySensor ||
         kind == EntityKind::TextSensor;
}

// Whether a command has the type that its handler reads.
bool fits(EntityKind kind, const Value& value) {
  switch (kind) {
    case EntityKind::Switch:
    case EntityKind::Button:
      return std::holds_alternative<bool>(value);
    case EntityKind::Number:
      return std::holds_alternative<float>(value);
    case EntityKind::Select:
      return std::holds_alternative<EnumIndex>(value);
    case EntityKind::Text:
    case EntityKind::Date:
    case EntityKind::Time:
    case EntityKind::DateTime:
    case EntityKind::AlarmPanel:
      return std::holds_alternative<std::string>(value);
    case EntityKind::Notify:
    case EntityKind::Action:
      return std::holds_alternative<Part>(value);
    case EntityKind::InfraredEmitter:
      return signal_of(value).has_value();
    case EntityKind::RadioTransmitter:
      return radio_signal_of(value).has_value();
    default:
      return has_attributes(kind) && std::holds_alternative<Attributes>(value);
  }
}

// A text in an array that may have no room left for the 0 at its end.
template <size_t N>
std::string text_of(const char (&text)[N]) {
  return std::string(text, std::find(text, text + N, '\0'));
}

std::optional<SigningKey> parse_signing_key(const std::string& base64) {
  const Result<Bytes> bytes = from_base64(base64);
  SigningKey key;
  if (!bytes || bytes->size() != key.size()) return std::nullopt;
  std::copy(bytes->begin(), bytes->end(), key.begin());
  return key;
}

const char* describe(Notice notice) {
  switch (notice) {
    case Notice::GaveUp:
      return "the bridge does not answer. If it forgot this device or was replaced, pair again";
    case Notice::Paired:
      return "paired";
    case Notice::PairingFailed:
      return "pairing failed: no bridge answered. Turn on \"Pair new devices\" in Home Assistant and "
             "hold the device within a meter of the bridge. \"Last pairing result\" says "
             "if it refused this device";
    case Notice::WrongPairingCode:
      return "pairing failed: enter this device's code when you start pairing in Home Assistant, then "
             "take the device's power off and on";
    case Notice::Forgotten:
      return "this device was forgotten in Home Assistant. To use it again, turn on \"Pair new "
             "devices\" and take its power off and on";
  }
  return "";
}

}  // namespace

DeviceDriver::DeviceDriver(DevicePort& port, DeviceOptions options)
    : port_(port),
      pairing_code_(std::move(options.pairing_code)),
      stays_awake_(options.stays_awake),
      relay_(options.relay),
      long_range_(options.long_range),
      accept_update_risk_(options.accept_update_risk),
      wants_live_log_(options.live_log) {
  description_.name = std::move(options.name);
  description_.model = std::move(options.model);
  description_.sw_version = std::move(options.sw_version);
  description_.area = std::move(options.area);
  description_.expire_after_s = options.expire_after_s;
  if (options.updates) {
    description_.product = text_of(options.updates->product);
    description_.sw_version = text_of(options.updates->version);
    description_.build = options.updates->build;
    update_key_ = text_of(options.updates->public_key);
  }
  description_.sw_version = with_library_version(std::move(description_.sw_version));
}

uint8_t DeviceDriver::add(Entity entity, CommandHandler on_command) {
  if (session_) log("add: call it before begin(), or the bridge never hears of the entity");
  entity.id = static_cast<uint8_t>(description_.entities.size() + 1);
  description_.entities.push_back(std::move(entity));
  on_command_.push_back(std::move(on_command));
  attributes_.emplace_back();
  return description_.entities.back().id;
}

bool DeviceDriver::watch(std::string path, StateHandler on_state) {
  watches_.push_back(Watch{std::move(path), std::move(on_state), std::nullopt});
  if (!session_ || watch_all()) return true;
  watches_.pop_back();
  watch_all();
  return false;
}

bool DeviceDriver::watch_all() {
  std::vector<std::string> paths;
  for (const Watch& w : watches_) paths.push_back(w.path);
  return accepted("watch", session_->watch(paths));
}

bool DeviceDriver::begin() {
  if (session_) return true;
  if (relay_ && !stays_awake_) {
    log("relay: only a device with stays_awake can be one");
    return false;
  }
  if (long_range_ && !port_.has_long_range()) {
    log("long_range: only an ESP32 with ESP-IDF 5.4 or later has it, and not the ESP32-C2");
    long_range_ = false;
  }
  if (wants_live_log_ && !stays_awake_) {
    log("live_log: only a device with stays_awake has one");
  } else if (wants_live_log_ && !live_entity_) {
    Entity entity;
    entity.kind = EntityKind::Switch;
    entity.key = "live_log";
    entity.name = "Live log";
    entity.entity_category = "config";
    entity.icon = "mdi:text-box-search-outline";
    live_entity_ = add(std::move(entity),
                       [this](const Value& value) { set_live_log(std::get<bool>(value)); });
  }
  const std::vector<Entity>& entities = description_.entities;
  if (pairing_code_.empty() &&
      std::any_of(entities.begin(), entities.end(), opens_a_door)) {
    log("this device can open a door, so give it a pairing_code: without one, any bridge can pair "
        "with it while it is new");
  }
  if (pairing_code_.empty() &&
      std::any_of(entities.begin(), entities.end(),
                  [](const Entity& entity) { return entity.kind == EntityKind::AlarmPanel; })) {
    log("this device has an alarm, so give it a pairing_code: without one, any bridge can pair "
        "with it while it is new");
  }
  std::optional<SigningKey> update_key;
  if (!description_.product.empty() || !update_key_.empty()) {
    if (!port_.can_update()) {
      log("updates: this chip can't take them");
      return false;
    }
    if (!port_.keeps_old_firmware() && !accept_update_risk_) {
      log("updates: this chip can't go back to its old firmware. If a new one doesn't work, only a "
          "USB cable helps. To use updates anyway, set accept_update_risk");
      return false;
    }
    update_key = parse_signing_key(update_key_);
    if (!update_key || !valid_product(description_.product)) {
      log("updates: needs the public key from the ESP-NOW page or tools/ota.py, and a product of a-z, 0-9 and _");
      return false;
    }
  }
  if (port_.firmware_on_trial()) {
    if (update_key) {
      trial_ends_ = port_.now_ms() + kTrialMs;
    } else {
      port_.keep_firmware();  // it came another way
    }
  }
  repeat_at_ = port_.now_ms() + kRepeatMs;
  repeat_expiring_at_ = port_.now_ms() + description_.expire_after_s * 500u;
  bool woke = port_.wake_reason() != WakeReason::Reset;
  if (!open_session(woke, update_key)) return false;
  if (!watches_.empty() && !watch_all()) {
    session_.reset();
    return false;
  }
  if (!paired() && (stays_awake_ || !woke)) pair();
  // It is off after every start, whatever Home Assistant remembers
  if (session_ && live_entity_) set(*live_entity_, false);
  return session_.has_value();
}

// The results are on the heap for the stack of an ESP8266, which has 4 KB in all.
// test/esp8266/test_stack.cpp measures how much of it a device uses.
[[gnu::noinline]] bool DeviceDriver::open_session(
    bool& woke, const std::optional<SigningKey>& update_key) {
  DeviceConfig config{port_.mac(), description_, pairing_code_, stays_awake_};
  config.update_key = update_key;
  config.relay = relay_;
  config.long_range = long_range_;
  config.can_lower_power = port_.can_lower_power();
  config.hears_while_storing = port_.hears_while_storing();
  config.takes_long_frames = port_.takes_long_frames();
  if (!woke) config.start = port_.start_reason();
  // A button at the reset pin is how somebody wakes a sleeping device by hand, above all on an
  // ESP8266, where no other pin can. And a timer or a latch that cuts the power gives it power
  // for every report. Neither is news, and not worth a packet from a battery.
  if (!stays_awake_ && (config.start == StartReason::Reset || config.start == StartReason::Power)) {
    config.start = StartReason::None;
  }
  DeviceRtc rtc = port_.take_rtc();
  failed_starts_ = woke ? failed_starts(rtc) : 0;
  // The sleep after a start that failed stood for a restart, so this start is one after a reset
  if (failed_starts_ != 0) woke = false;
  if (!woke) rtc = DeviceRtc{};
  {
    const auto session = std::unique_ptr<Result<DeviceSession>>(
        new Result<DeviceSession>(DeviceSession::wake(config, rtc)));
    if (session->ok()) {
      session_.emplace(std::move(**session));
      low_power_ = session_->prefers_low_power();
      return true;
    }
    if (session->error() != Error::NoSavedState) {
      explain(session->error());
      return false;
    }
  }
  const std::optional<DeviceFlash> flash = port_.load();
  if (!flash) {
    fail("can't read the flash");
    return false;
  }
  const auto session = std::unique_ptr<Result<DeviceSession>>(
      new Result<DeviceSession>(DeviceSession::boot(config, *flash)));
  if (!session->ok()) {
    explain(session->error());
    return false;
  }
  session_.emplace(std::move(**session));
  return true;
}

void DeviceDriver::loop() {
  if (live_until_ && port_.now_ms() >= *live_until_) {
    set_live_log(false);
    set(*live_entity_, false);  // nobody has turned it off, so most likely nobody reads any more
  }
  // Also after the session started again
  if (session_ && session_->live_log() != live_log()) session_->set_live_log(live_log());
  if (session_ && !early_lines_.empty()) {
    for (const LogLine& line : early_lines_) session_->add_log(line.level, line.text, port_.now_ms());
    early_lines_.clear();
  }
  for (size_t i = 0; session_ && radio_on_ && i < kFramesPerLoop; ++i) {
    const std::optional<HeardFrame> frame = port_.receive();
    if (!frame) break;
    carry_out(session_->receive(frame->bytes, frame->from, port_.now_ms(), frame->rssi));
  }
  judge_firmware();
  if (!session_) return;
  if ((stays_awake_ || !session_->idle()) && !start_radio()) return;
  if (pair_at_ && port_.now_ms() >= *pair_at_) seek_bridge();
  repeat_values();
  carry_out(session_->tick(port_.now_ms()));
  if (sleep_ && session_ && finish()) {
    Sleep sleep = *sleep_;
    sleep.ms = sleep_ms(sleep.ms);
    suspend();
    port_.deep_sleep(sleep);
  }
}

bool DeviceDriver::queue_value(uint8_t entity, Value value) {
  if (!session_) return accepted("set", Error::NotStarted);
  const Entity* found = find_entity(description_, entity);
  if (!found || !has_attributes(found->kind)) {
    // A Sensor reports each time it measures, so one that stops is broken and has to expire
    const bool repeats = stays_awake_ && found &&
                         !(found->kind == EntityKind::Sensor && expires(*found));
    ReportItem item{entity, repeats ? value : Value()};
    if (!accepted("set", session_->set_value(entity, std::move(value)))) return false;
    if (repeats) keep_repeating(std::move(item));
    return true;
  }
  Attributes all;
  if (const Attributes* newer = std::get_if<Attributes>(&value)) {
    all = attributes_[entity - 1];
    update_state(all, *newer);
    value = all;
  }
  if (!accepted("set", session_->set_value(entity, std::move(value)))) return false;
  attributes_[entity - 1] = std::move(all);
  return true;
}

void DeviceDriver::keep_repeating(ReportItem item) {
  const auto same = std::find_if(
      repeated_.begin(), repeated_.end(),
      [&](const ReportItem& other) { return other.entity_id == item.entity_id; });
  if (same != repeated_.end()) {
    *same = std::move(item);
    return;
  }
  repeated_.push_back(std::move(item));
}

bool DeviceDriver::expires(const Entity& entity) const {
  return description_.expire_after_s > 0 && can_expire(entity.kind);
}

void DeviceDriver::repeat_values() {
  if (!stays_awake_) return;
  const uint64_t now = port_.now_ms();
  // Those that expire after half of that time
  const bool before_expiry = description_.expire_after_s > 0 && now >= repeat_expiring_at_;
  if (before_expiry) repeat_expiring_at_ = now + description_.expire_after_s * 500u;
  const bool others = now >= repeat_at_;
  if (others) repeat_at_ = now + kRepeatMs;
  if (!before_expiry && !others) return;
  for (const ReportItem& item : repeated_) {
    if (expires(*find_entity(description_, item.entity_id)) ? before_expiry : others) {
      accepted("set", session_->set_value(item.entity_id, item.value));
    }
  }
  if (!others) return;
  for (size_t i = 0; i < attributes_.size(); ++i) {
    if (attributes_[i].items().empty()) continue;
    accepted("set", session_->set_value(static_cast<uint8_t>(i + 1), attributes_[i]));
  }
}

const Attributes& DeviceDriver::attributes(uint8_t entity) const {
  static const Attributes kNone;
  return entity > 0 && entity <= attributes_.size() ? attributes_[entity - 1] : kNone;
}

bool DeviceDriver::fire(uint8_t event, std::string_view option) {
  if (!session_) return accepted("fire", Error::NotStarted);
  const Entity* entity = find_entity(description_, event);
  if (!entity) return accepted("fire", Error::UnknownEntity);
  const auto found = std::find(entity->options.begin(), entity->options.end(), option);
  if (found == entity->options.end()) return accepted("fire", Error::BadValue);
  const auto index = static_cast<uint8_t>(found - entity->options.begin());
  return accepted("fire", session_->add_event(event, index));
}

bool DeviceDriver::scan(uint8_t scanner, std::string_view tag) {
  if (!session_) return accepted("scan", Error::NotStarted);
  return accepted("scan", session_->add_scan(scanner, std::string(tag)));
}

bool DeviceDriver::hear(uint8_t receiver, const Signal& signal) {
  if (!session_) return accepted("hear", Error::NotStarted);
  if (!is_a(receiver, EntityKind::InfraredReceiver)) return accepted("hear", Error::BadValue);
  const Result<Bytes> content = encode(signal);
  return accepted("hear", content ? session_->add_content(receiver, *content) : content.error());
}

bool DeviceDriver::hear_radio(uint8_t receiver, const RadioSignal& signal) {
  if (!session_) return accepted("hear_radio", Error::NotStarted);
  if (!is_a(receiver, EntityKind::RadioReceiver)) return accepted("hear_radio", Error::BadValue);
  const Result<Bytes> content = encode(signal);
  // Too long for a remote, or nothing at all. That is no fault, so the log stays quiet
  if (!content) return false;
  const size_t parts = (content->size() + kPartSize - 1) / kPartSize;
  if (!radio_filters_[receiver].passes(signal, parts, port_.now_ms())) return false;
  return accepted("hear_radio", session_->add_content(receiver, *content));
}

bool DeviceDriver::is_a(uint8_t id, EntityKind kind) const {
  const Entity* entity = find_entity(description_, id);
  return entity && entity->kind == kind;
}

bool DeviceDriver::send_picture(uint8_t camera, std::shared_ptr<const uint8_t> data, size_t size) {
  if (!session_) return accepted("send_picture", Error::NotStarted);
  return accepted("send_picture", session_->send_picture(camera, std::move(data), size));
}

bool DeviceDriver::call(const Call& call) {
  if (!session_) return accepted("call", Error::NotStarted);
  return accepted("call", session_->add_call(call));
}

void DeviceDriver::set_live_log(bool on) {
  live_until_.reset();
  if (on) live_until_ = port_.now_ms() + kLiveLogMs;
  if (session_) session_->set_live_log(on);
}

void DeviceDriver::log(LogLevel level, std::string_view text) {
  if (session_) return session_->add_log(level, text, port_.now_ms());
  if (early_lines_.size() < kMaxLogLines) early_lines_.push_back({level, std::string(text)});
}

void DeviceDriver::pair() {
  pair_wait_ms_ = kFirstPairWaitMs;
  seek_bridge();
}

void DeviceDriver::seek_bridge() {
  pair_at_.reset();
  // The key needs good random numbers, and the chip has them only with the radio on.
  if (!session_ || !start_radio()) return;
  pairing_ = accepted("pair", session_->start_pairing());
  if (pairing_) log("looking for a bridge: turn on \"Pair new devices\" in Home Assistant");
}

// Sleep

void DeviceDriver::sleep(const Sleep& sleep) {
  if (stays_awake_) {
    log("sleep: a device with stays_awake never sleeps");
    return;
  }
  // Once, because a sketch can call this from loop()
  const uint64_t expires_after_ms = description_.expire_after_s * uint64_t{1000};
  if (!sleep_ && expires_after_ms != 0 && (sleep.ms == 0 || sleep.ms * 2 > expires_after_ms)) {
    log("sleep: expire_after_s is less than twice this long, so values become unavailable when "
        "one report is late or lost");
  }
  sleep_ = sleep;
}

bool DeviceDriver::finish() {
  if (!session_) return true;
  if (!session_->idle()) return false;
  const std::vector<Entity>& entities = description_.entities;
  const bool obeys = std::any_of(entities.begin(), entities.end(),
                                 [](const Entity& e) { return is_control(e.kind); });
  if (!paired() || (trial_ends_ ? session_->reached_bridge() : talked_ || !obeys)) return true;
  // The answer to any packet says if commands wait. Without one, ask.
  session_->poll();
  talked_ = true;
  return false;
}

// While Home Assistant or the bridge restarts, a device that sleeps for hours could otherwise
// leave an open door or a leak unknown for as long.
uint64_t DeviceDriver::sleep_ms(uint64_t ms) const {
  if (!session_ || !port_.has_rtc()) return ms;  // it would wake every minute forever
  const std::optional<uint32_t> late = session_->late_after_ms();
  return late ? std::min<uint64_t>(ms, *late) : ms;
}

void DeviceDriver::suspend() {
  if (!session_) return;
  port_.keep_rtc(session_->sleep(static_cast<uint32_t>(port_.now_ms())));
  session_.reset();
  if (radio_on_) port_.stop_radio();
  radio_on_ = false;
}

// Effects

bool DeviceDriver::start_radio() {
  if (radio_on_) return true;
  radio_on_ = port_.start_radio(relay_);
  if (!radio_on_) fail("can't start the radio");
  if (radio_on_ && long_range_) port_.use_long_range();
  return radio_on_;
}

// Handlers can call anything, also suspend(). So session_ may be gone after each.
void DeviceDriver::carry_out(const DeviceEffects& effects) {
  if (effects.save && !port_.save(*effects.save)) return fail("can't write to the flash");
  for (const ReportItem& command : effects.commands) obey(command);
  for (const StateValue& state : effects.states) hand_out(state);
  if (!session_) return;
  if (effects.pass_on) port_.send(*effects.pass_on);
  if (effects.channel) port_.set_channel(*effects.channel);
  if (effects.low_power) port_.set_low_power(*effects.low_power);
  if (effects.send) {
    port_.send(*effects.send);
    talked_ = true;
  }
  if (session_->prefers_low_power() != low_power_) {
    low_power_ = !low_power_;
    log(low_power_ ? "the bridge hears this board only at low power, so it uses that. The range is "
                     "shorter"
                   : "back to full power");
  }
  if (effects.new_bridge) repeat_at_ = repeat_expiring_at_ = port_.now_ms();
  if (effects.notice) heed(*effects.notice);
  if (effects.firmware) {
    // The bridge can already work on the next part in that time. Its answer waits in the radio.
    if (port_.hears_while_storing()) carry_out(session_->tick(port_.now_ms()));
    store(*effects.firmware);
  }
  if (effects.restart && session_) {
    log("the new firmware is ready, restarting");
    suspend();
    port_.restart();
  }
}

void DeviceDriver::obey(const ReportItem& command) {
  const Entity* entity = find_entity(description_, command.entity_id);
  if (!session_ || !entity || !fits(entity->kind, command.value)) return;
  if (const Attributes* values = std::get_if<Attributes>(&command.value)) {
    Attributes state = *values;
    for (const Attributes::Item& item : values->items()) {
      if (!find_rule(entity->kind, item.attr)->in_state) state.remove(item.attr);
    }
    if (!moves(entity->kind)) queue_value(command.entity_id, std::move(state));
  } else if (entity->kind != EntityKind::Button && entity->kind != EntityKind::AlarmPanel &&
             !comes_in_parts(entity->kind)) {
    queue_value(command.entity_id, command.value);
  }
  const CommandHandler& on_command = on_command_[command.entity_id - 1];
  if (!on_command) return;
  if (entity->kind == EntityKind::Notify || entity->kind == EntityKind::Action) {
    const Bytes& text = std::get<Part>(command.value).data;
    on_command(std::string(text.begin(), text.end()));
  } else {
    on_command(command.value);
  }
}

void DeviceDriver::hand_out(const StateValue& state) {
  for (size_t i = 0; i < watches_.size(); ++i) {
    Watch& watch = watches_[i];
    // The session asks again now and then, and gets the same states.
    if (watch.path != state.path || (watch.last && watch.last->value == state.value)) continue;
    watch.last = state;
    // A copy, because the handler may add a watch and so move this one.
    const StateHandler on_state = watch.on_state;
    if (on_state) on_state(state.value);
  }
}

void DeviceDriver::heed(Notice notice) {
  log(describe(notice));
  if (notice != Notice::GaveUp && notice != Notice::Forgotten) pairing_ = false;
  if (on_notice_) on_notice_(notice);
  const bool failed = notice == Notice::PairingFailed || notice == Notice::WrongPairingCode;
  // Like a new device: on a battery, only a reset starts the search
  if ((!failed && notice != Notice::Forgotten) || !stays_awake_ || paired()) return;
  if (notice != Notice::WrongPairingCode || pairing_code_.empty()) return seek_bridge();
  // Somebody could try all short codes on a device that waits for its bridge for weeks
  pair_at_ = port_.now_ms() + pair_wait_ms_;
  pair_wait_ms_ = std::min(2 * pair_wait_ms_, kLongestPairWaitMs);
}

// Updates

void DeviceDriver::store(const FirmwarePart& part) {
  if (!session_) return;
  if (part.offset == 0) log("gets a new firmware from the bridge");
  const uint64_t started = port_.now_ms();
  if (const std::optional<UpdateProblem> problem = port_.store_firmware(part)) {
    log((std::string("no update: ") + update_problem_text(*problem)).c_str());
    session_->update_failed(*problem);
  } else {
    session_->part_stored(static_cast<uint32_t>(port_.now_ms() - started));
  }
}

// A new firmware has to show that it can still get the next one.
void DeviceDriver::judge_firmware() {
  if (!trial_ends_) return;
  if (session_ && session_->reached_bridge()) {
    trial_ends_.reset();
    port_.keep_firmware();
    log("the new firmware works");
  } else if (port_.now_ms() >= *trial_ends_) {
    trial_ends_.reset();
    session_.reset();
    log("the new firmware can't reach the bridge, going back to the old one");
    port_.restart();
  }
}

// Errors

bool DeviceDriver::accepted(const char* what, const Result<void>& result) {
  if (result) return true;
  log((std::string(what) + ": " + error_text(result.error())).c_str());
  return false;
}

void DeviceDriver::explain(Error error) {
  for (const Entity& entity : description_.entities) {
    Description alone;
    alone.entities.push_back(entity);
    const Result<Bytes> encoded = encode(alone);
    const Result<void> usable = encoded ? check_storable(*encoded, alone) : encoded.error();
    if (!usable) accepted(("entity '" + entity.key + "'").c_str(), usable);
  }
  accepted("can't start", error);
}

// Without its flash or its radio, a device can only try again from the start. One that
// sleeps does that after a sleep, which is longer each time: see kFailedStartPauseMs.
void DeviceDriver::fail(const char* reason) {
  session_.reset();
  log(reason);
  if (stays_awake_) {
    port_.restart();
    return;
  }
  if (radio_on_) port_.stop_radio();
  radio_on_ = false;
  Sleep pause = sleep_.value_or(Sleep{});  // its pins wake it for a try, too
  pause.ms = kUncountedPauseMs;
  if (port_.has_rtc()) {
    pause.ms = kFailedStartPauseMs[std::min<size_t>(failed_starts_, std::size(kFailedStartPauseMs) - 1)];
    port_.keep_rtc(failed_start(static_cast<uint8_t>(std::min(failed_starts_ + 1, 255))));
  }
  port_.deep_sleep(pause);
}

void DeviceDriver::log(const char* text) { on_log_ ? on_log_(text) : port_.log(text); }

}  // namespace e2m
