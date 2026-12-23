#include "espnow2mqtt/device_driver.h"

#include <algorithm>
#include <utility>

namespace e2m {
namespace {

constexpr size_t kFramesPerLoop = 8;

bool is_control(EntityKind kind) {
  return kind == EntityKind::Number || kind == EntityKind::Switch || kind == EntityKind::Select ||
         kind == EntityKind::Button;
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
    default:
      return false;
  }
}

const char* describe(Notice notice) {
  switch (notice) {
    case Notice::GaveUp:
      return "the bridge does not answer. If it forgot this device or was replaced, pair again";
    case Notice::Paired:
      return "paired";
    case Notice::PairingFailed:
      return "pairing failed: no bridge answered. Turn on \"Pair new devices\" in Home Assistant and "
             "hold the device within a meter of the bridge";
    case Notice::WrongPairingCode:
      return "pairing failed: type this device's code into \"Pairing code\" in Home Assistant first";
    case Notice::Forgotten:
      return "this device was forgotten in Home Assistant. To use it again, turn on \"Pair new "
             "devices\" and restart it";
  }
  return "";
}

}  // namespace

DeviceDriver::DeviceDriver(DevicePort& port, DeviceOptions options)
    : port_(port),
      pairing_code_(std::move(options.pairing_code)),
      stays_awake_(options.stays_awake) {
  description_.name = std::move(options.name);
  description_.model = std::move(options.model);
  description_.sw_version = std::move(options.sw_version);
  description_.expire_after_s = options.expire_after_s;
}

uint8_t DeviceDriver::add(Entity entity, CommandHandler on_command) {
  entity.id = static_cast<uint8_t>(description_.entities.size() + 1);
  description_.entities.push_back(std::move(entity));
  on_command_.push_back(std::move(on_command));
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
  const bool woke = port_.wake_reason() != WakeReason::Reset;
  if (!open_session(woke)) return false;
  if (!watches_.empty() && !watch_all()) {
    session_.reset();
    return false;
  }
  if (!paired() && (stays_awake_ || !woke)) pair();
  return session_.has_value();
}

// Not a part of begin(), because a session on the stack is large and pair()
// needs that room. An ESP8266 has 4 KB in all.
[[gnu::noinline]] bool DeviceDriver::open_session(bool woke) {
  const DeviceConfig config{port_.mac(), description_, pairing_code_, stays_awake_};
  DeviceRtc rtc = port_.take_rtc();
  if (!woke) rtc = DeviceRtc{};
  {
    Result<DeviceSession> session = DeviceSession::wake(config, rtc);
    if (session) {
      session_.emplace(std::move(*session));
      return true;
    }
    if (session.error() != Error::NoSavedState) {
      explain(session.error());
      return false;
    }
  }
  const std::optional<DeviceFlash> flash = port_.load();
  if (!flash) {
    fail("can't read the flash");
    return false;
  }
  Result<DeviceSession> session = DeviceSession::boot(config, *flash);
  if (!session) {
    explain(session.error());
    return false;
  }
  session_.emplace(std::move(*session));
  return true;
}

void DeviceDriver::loop() {
  for (size_t i = 0; session_ && radio_on_ && i < kFramesPerLoop; ++i) {
    const std::optional<Bytes> frame = port_.receive();
    if (!frame) break;
    carry_out(session_->receive(*frame, port_.now_ms()));
  }
  if (!session_) return;
  if ((stays_awake_ || !session_->idle()) && !start_radio()) return;
  carry_out(session_->tick(port_.now_ms()));
  if (sleep_ && session_ && finish()) {
    const Sleep sleep = *sleep_;
    suspend();
    port_.deep_sleep(sleep);
  }
}

bool DeviceDriver::queue_value(uint8_t entity, Value value) {
  if (!session_) return accepted("set", Error::NotStarted);
  return accepted("set", session_->set_value(entity, std::move(value)));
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

bool DeviceDriver::call(const Call& call) {
  if (!session_) return accepted("call", Error::NotStarted);
  return accepted("call", session_->add_call(call));
}

void DeviceDriver::pair() {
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
  sleep_ = sleep;
}

bool DeviceDriver::finish() {
  if (!session_) return true;
  if (!session_->idle()) return false;
  const std::vector<Entity>& entities = description_.entities;
  const bool obeys = std::any_of(entities.begin(), entities.end(),
                                 [](const Entity& e) { return is_control(e.kind); });
  if (talked_ || !obeys || !paired()) return true;
  // The answer to any packet says if commands wait. Without one, ask.
  session_->poll();
  talked_ = true;
  return false;
}

void DeviceDriver::suspend() {
  if (!session_) return;
  port_.keep_rtc(session_->sleep());
  session_.reset();
  if (radio_on_) port_.stop_radio();
  radio_on_ = false;
}

// Effects

bool DeviceDriver::start_radio() {
  if (radio_on_) return true;
  radio_on_ = port_.start_radio();
  if (!radio_on_) fail("can't start the radio");
  return radio_on_;
}

// Handlers can call anything, also suspend(). So session_ may be gone after each.
void DeviceDriver::carry_out(const DeviceEffects& effects) {
  if (effects.save && !port_.save(*effects.save)) return fail("can't write to the flash");
  for (const ReportItem& command : effects.commands) obey(command);
  for (const StateValue& state : effects.states) hand_out(state);
  if (!session_) return;
  if (effects.channel) port_.set_channel(*effects.channel);
  if (effects.send) {
    port_.send(*effects.send);
    talked_ = true;
  }
  if (effects.notice) heed(*effects.notice);
}

void DeviceDriver::obey(const ReportItem& command) {
  const Entity* entity = find_entity(description_, command.entity_id);
  if (!session_ || !entity || !fits(entity->kind, command.value)) return;
  if (entity->kind != EntityKind::Button) queue_value(command.entity_id, command.value);
  const CommandHandler& on_command = on_command_[command.entity_id - 1];
  if (on_command) on_command(command.value);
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
  if ((failed || notice == Notice::Forgotten) && stays_awake_ && !paired()) pair();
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

// Without its flash or its radio, a device can only try again from the start.
void DeviceDriver::fail(const char* reason) {
  session_.reset();
  log(reason);
  port_.restart();
}

void DeviceDriver::log(const char* text) { on_log_ ? on_log_(text) : port_.log(text); }

}  // namespace e2m
