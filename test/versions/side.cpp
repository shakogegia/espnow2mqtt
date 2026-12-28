// Compiled twice: with an old release of the library, which gets the namespace e2m_old,
// and with the code as it is now. If a change to the library's interface breaks the old
// one, tell them apart with E2M_RELEASE, which is 1100 for version 0.11.0.
#include "sides.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <optional>
#include <type_traits>
#include <variant>

#include "espnow2mqtt/bridge.h"
#include "espnow2mqtt/device_driver.h"

#ifdef E2M_RELEASE
#define SIDE old_release
#else
#define SIDE this_code
#define E2M_RELEASE 999999
#endif

namespace versions::SIDE {

using namespace e2m;

namespace {

constexpr Mac kBridge = {0x34, 0x85, 0x18, 0x0d, 0x0e, 0x0f};
constexpr Mac kGarage = {0x34, 0x85, 0x18, 0x0d, 0x0e, 0x10};
constexpr Mac kDevice = {0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc3};
constexpr uint8_t kChannel = 6;

template <class T>
Raw to_raw(const T& value) {
  static_assert(std::is_trivially_copyable_v<T>);
  Raw raw(sizeof value);
  std::memcpy(raw.data(), &value, sizeof value);
  return raw;
}

Raw to_raw(const Mac& mac) { return Raw(mac.begin(), mac.end()); }

class Bridge final : public BridgeSide {
 public:
  Bridge(BridgeFlash& flash, uint64_t now)
      : flash_(flash), bridge_(flash.is_garage ? BridgeId(kGarage, "garage") : BridgeId(kBridge), flash.epoch += 1000, now) {
    const bool is_new = flash.devices.empty();
    for (const BridgeFlash::Device& saved : flash.devices) {
      DeviceRecord record;
      std::copy(saved.mac.begin(), saved.mac.end(), record.mac.begin());
      std::copy(saved.key.begin(), saved.key.end(), record.saved.key.bytes.begin());
      record.saved.description = saved.description;
      bridge_.restore(record, saved.settings);
    }
#if E2M_RELEASE >= 1000
    bridge_.restore_links(flash.links);
#endif
#if E2M_RELEASE > 2100
    bridge_.can_send(kAllWays);
#endif
    BackupKey key{};
    key.fill(7);
    (void)bridge_.enable_backup(key, is_new);
  }

  Output connect(uint64_t now) override { return keep(bridge_.on_mqtt_connected(now)); }
  Output tick(uint64_t now) override { return keep(bridge_.tick(now)); }
  Output message(const Message& message, uint64_t now) override {
    return keep(bridge_.on_mqtt_message(message.topic, message.payload, now));
  }
  Output receive(const Raw& frame, uint64_t now) override {
    return keep(bridge_.receive(frame, RadioInfo{kDevice, -40}, now));
  }

 private:
  BridgeFlash::Device& saved(const Mac& mac) {
    const Raw raw = to_raw(mac);
    for (BridgeFlash::Device& device : flash_.devices) {
      if (device.mac == raw) return device;
    }
    return flash_.devices.emplace_back(BridgeFlash::Device{raw, {}, {}, {}});
  }

  Output keep(const Effects& effects) {
    Output output;
    if (effects.restore) {
      flash_.devices.clear();
      for (const auto& device : effects.restore->devices) {
        saved(device.mac).key.assign(device.key.bytes.begin(), device.key.bytes.end());
      }
      flash_.epoch = *epoch_after_restore(effects.restore->epoch, flash_.epoch, 77);
      output.restart = true;
    }
    if (effects.epoch) flash_.epoch = std::max(flash_.epoch, *effects.epoch);
    for (const DeviceRecord& record : effects.save) {
      BridgeFlash::Device& device = saved(record.mac);
      device.key.assign(record.saved.key.bytes.begin(), record.saved.key.bytes.end());
      device.description = record.saved.description;
    }
    for (const SettingsRecord& record : effects.settings) saved(record.mac).settings = record.settings;
    for (const Mac& mac : effects.erase) {
      std::erase_if(flash_.devices, [&](const auto& device) { return device.mac == to_raw(mac); });
    }
#if E2M_RELEASE >= 1000
    if (effects.links) flash_.links = *effects.links;
#endif
    output.unsubscribe = effects.unsubscribe;
    output.subscribe = effects.subscribe;
    for (const Publish& message : effects.publish) {
      output.publish.push_back({message.topic, message.payload, message.retain});
    }
    for (const Frame& frame : effects.send) output.send.push_back(frame.bytes);
    return output;
  }

  BridgeFlash& flash_;
  e2m::Bridge bridge_;
};

std::string to_text(const Value& value) {
  if (const auto* on = std::get_if<bool>(&value)) return *on ? "on" : "off";
  if (const auto* number = std::get_if<float>(&value)) return std::to_string(std::lround(*number * 10)) + "/10";
  if (const auto* text = std::get_if<std::string>(&value)) return *text;
  if (const auto* option = std::get_if<EnumIndex>(&value)) return "option " + std::to_string(option->index);
  if (const auto* attributes = std::get_if<Attributes>(&value)) {
    std::string all;
    for (const auto& item : attributes->items()) {
      if (!all.empty()) all += " ";
      all += std::to_string(static_cast<int>(item.attr)) + "=" + std::to_string(std::lround(item.value * 10)) + "/10";
    }
    return all;
  }
  return "something else";
}

class Device final : public DeviceSide, private DevicePort {
 public:
  Device(DeviceMemory& memory, DeviceWorld& world, DeviceStart start)
      : memory_(memory), world_(world), start_(start), updates_(updates(start)), driver_(*this, options()) {
    add(EntityKind::Sensor, "temperature", [](Entity& e) {
      e.unit = "°C";
      e.device_class = "temperature";
      e.decimals = 1;
    });
    add(EntityKind::BinarySensor, "door", [](Entity& e) { e.device_class = "door"; });
    add(EntityKind::TextSensor, "info");
    add(EntityKind::Switch, "relay");
    add(EntityKind::Number, "level", [](Entity& e) { e.range = Range{0, 100, 1}; });
    add(EntityKind::Select, "mode", [](Entity& e) { e.options = {"slow", "fast"}; });
    add(EntityKind::Button, "reset");
    add(EntityKind::Event, "press", [](Entity& e) { e.options = {"single", "double"}; });
    add(EntityKind::Light, "lamp", [](Entity& e) {
      e.attributes = {{Attr::On}, {Attr::Brightness}, {Attr::Color}, {Attr::Effect, {"Rainbow"}}};
    });
    add(EntityKind::Cover, "blind", [](Entity& e) { e.attributes = {{Attr::Position}, {Attr::Motion}}; });
    add(EntityKind::Climate, "heating", [](Entity& e) {
      e.range = Range{5, 30, 0.5};
      e.attributes = {{Attr::Mode, {"off", "heat"}}, {Attr::CurrentTemperature}, {Attr::TargetTemperature}};
    });
    add(EntityKind::Text, "note");
#if E2M_RELEASE >= 1000
    if (start.has_tag) add(EntityKind::Tag, "tag");
#endif
    driver_.watch("light.desk", [this](const std::optional<std::string>& state) {
      world_.heard.push_back("light.desk is " + state.value_or("unknown"));
    });
    require(driver_.begin(), "begin() failed");
  }

  void loop() override { driver_.loop(); }
  bool is_asleep() override { return asleep_; }
  void sleep() override { driver_.sleep(Sleep{5000}); }

  void report(int round) override {
    set("temperature", 20.0f + round);
    set("door", round % 2 == 0);
    set("info", "round " + std::to_string(round));
    set("relay", round % 2 == 1);
    set("level", 10.0f + round);
    set("mode", EnumIndex{0});
    set("lamp", Attributes{{Attr::On, 1.0f}, {Attr::Brightness, 50.0f + round}, {Attr::Color, 255.0f * 256}, {Attr::Effect, 0.0f}});
    set("blind", Attributes{{Attr::Position, 10.0f + round}});
    set("heating", Attributes{{Attr::Mode, 1.0f}, {Attr::CurrentTemperature, 19.5f}, {Attr::TargetTemperature, 20.0f + round}});
    set("note", "note " + std::to_string(round));
    require(driver_.fire(ids_["press"], round % 2 ? "single" : "double"), "fire() failed");
#if E2M_RELEASE >= 1000
    if (start_.has_tag) require(driver_.scan(ids_["tag"], "04-A1-" + std::to_string(round)), "scan() failed");
#endif
    require(driver_.call(Call{"light.toggle", "light.desk", "{\"n\":" + std::to_string(round) + "}"}), "call() failed");
    sleep();
  }

 private:
  static Updates updates(const DeviceStart& start) {
    Updates updates{};
    std::strcpy(updates.product, "everything");
    std::strcpy(updates.version, "1.0.0");
    start.update_key.copy(updates.public_key, sizeof updates.public_key - 1);
    updates.build = 1;
    return updates;
  }

  DeviceOptions options() const {
    DeviceOptions options;
    options.name = "Everything";
    options.model = "Test";
    options.sw_version = "1.0.0";
    options.stays_awake = start_.stays_awake;
    options.pairing_code = start_.pairing_code;
    if (takes_updates()) options.updates = &updates_;
    return options;
  }

  void add(EntityKind kind, const char* key, void (*fill)(Entity&) = [](Entity&) {}) {
    Entity entity;
    entity.kind = kind;
    entity.key = key;
    entity.name = key;
    fill(entity);
    ids_[key] = driver_.add(entity, [this, key](const Value& value) {
      world_.heard.push_back(std::string(key) + " " + to_text(value));
    });
  }

  template <class T>
  void set(const char* key, const T& value) {
    require(driver_.set(ids_[key], value), "set() failed");
  }

  void require(bool worked, const char* problem) {
    if (!worked) world_.problems.push_back(problem);
  }

  Mac mac() override { return kDevice; }
  uint64_t now_ms() override { return world_.now; }
  WakeReason wake_reason() override { return start_.from_sleep ? WakeReason::Timer : WakeReason::Reset; }

  DeviceRtc take_rtc() override {
    DeviceRtc rtc{};
    if (start_.from_sleep) std::memcpy(&rtc, memory_.rtc.data(), sizeof rtc);
    memory_.rtc.clear();
    return rtc;
  }
  void keep_rtc(const DeviceRtc& rtc) override { memory_.rtc = to_raw(rtc); }

  std::optional<DeviceFlash> load() override {
    DeviceFlash flash{};
    // As on the chips: another size means that the device has to pair again.
    require(memory_.flash.empty() || memory_.flash.size() == sizeof flash, "the flash has another size");
    if (memory_.flash.size() == sizeof flash) std::memcpy(&flash, memory_.flash.data(), sizeof flash);
    return flash;
  }
  bool save(const DeviceFlash& flash) override {
    memory_.flash = to_raw(flash);
    return true;
  }

  bool start_radio(bool) override { return true; }
  void stop_radio() override {}
  void set_channel(uint8_t channel) override { channel_ = channel; }
  void send(const Frame& frame) override {
    if (channel_ == kChannel) world_.to_bridge(frame.bytes);
  }
  std::optional<HeardFrame> receive() override {
    if (world_.to_device.empty()) return std::nullopt;
    const Result<Header> header = peek_header(world_.to_device.front());
    HeardFrame frame{header ? header->origin : kBridge, world_.to_device.front()};
    world_.to_device.erase(world_.to_device.begin());
    return frame;
  }

  void deep_sleep(const Sleep&) override { asleep_ = true; }
  void restart() override {
    if (!world_.updated) world_.problems.push_back("the device restarted");
  }
  void log(const char*) override {}

#if E2M_RELEASE > 2100
  bool takes_long_frames() override { return true; }
#endif

  bool takes_updates() const { return !start_.update_key.empty(); }
  bool can_update() override { return takes_updates(); }
  std::optional<UpdateProblem> store_firmware(const FirmwarePart& part) override {
    if (part.offset == 0) world_.firmware.clear();
    require(part.offset == world_.firmware.size(), "a piece of the firmware is missing");
    world_.firmware.insert(world_.firmware.end(), part.data.begin(), part.data.end());
    world_.updated = part.last;
    return std::nullopt;
  }

  DeviceMemory& memory_;
  DeviceWorld& world_;
  const DeviceStart start_;
  const Updates updates_;
  bool asleep_ = false;
  uint8_t channel_ = 0;
  DeviceDriver driver_;
  std::map<std::string, uint8_t> ids_;
};

}  // namespace

#if E2M_RELEASE < 999999
const bool kKnowsTags = E2M_RELEASE >= 1000;
const bool kHasLinks = E2M_RELEASE >= 1000;
const bool kHidesShortCodes = E2M_RELEASE >= 2100;
#endif

std::unique_ptr<BridgeSide> make_bridge(BridgeFlash& flash, uint64_t now) {
  return std::make_unique<Bridge>(flash, now);
}

std::unique_ptr<DeviceSide> make_device(DeviceMemory& memory, DeviceWorld& world, DeviceStart start) {
  return std::make_unique<Device>(memory, world, start);
}

}  // namespace versions::SIDE
