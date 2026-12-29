// Runs a DeviceDriver on a simulated chip against a real Bridge. The chip can
// lose power at any call, its flash can fail, and its RTC memory can go bad.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <utility>

#include "check.h"
#include "espnow2mqtt/action.h"
#include "espnow2mqtt/bridge.h"
#include "espnow2mqtt/device_driver.h"

using namespace e2m;

namespace {

const Mac kDeviceMac = {0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc3};
const Mac kBridgeMac = {0x34, 0x85, 0x18, 0x0d, 0x0e, 0x0f};
constexpr uint8_t kHome = 12;
const std::string kPrefix = "espnow2mqtt/246f28a1b2c3/";
constexpr int kNever = -1;

struct Air {
  uint64_t now = 100000;
  std::optional<Bridge> bridge;
  uint32_t bridge_epoch = 0;
  std::map<Mac, SavedDevice> bridge_flash;
  bool answers = true;  // false: the bridge is out of range
  std::vector<Publish> published;
  std::deque<Bytes> to_device;

  // The content of each sequence number. A second content for one of them
  // would repeat a nonce.
  std::map<std::pair<uint32_t, uint32_t>, Bytes> sent;

  Air() { start_bridge(); }

  void start_bridge() {
    bridge.emplace(kBridgeMac, bridge_epoch += kEpochBlock, now);
    for (const auto& [mac, saved] : bridge_flash) bridge->restore(DeviceRecord{mac, saved});
    keep(bridge->on_mqtt_connected(now));
    keep(bridge->on_mqtt_message(bridge->id().topic(kClaimPart), claim_text({kBridgeMac}), now));
    now += kRequestLifetimeMs;
    keep(bridge->tick(now));
  }

  void keep(Effects effects) {
    for (const DeviceRecord& record : effects.save) bridge_flash[record.mac] = record.saved;
    for (const Mac& mac : effects.erase) bridge_flash.erase(mac);
    for (Publish& p : effects.publish) published.push_back(std::move(p));
    for (Frame& frame : effects.send) to_device.push_back(std::move(frame.bytes));
  }

  void mqtt(const std::string& topic, const std::string& payload) {
    keep(bridge->on_mqtt_message(topic, payload, now));
  }

  std::vector<std::string> on(const std::string& topic) const {
    std::vector<std::string> payloads;
    for (const Publish& p : published) {
      if (p.topic == topic) payloads.push_back(p.payload);
    }
    return payloads;
  }

  // The last value of a key in the state messages.
  std::string state(const std::string& key) const {
    const std::vector<std::string> values = on(kPrefix + "state/" + key);
    return values.empty() ? "(none)" : values.back();
  }
};

struct Chip final : DevicePort {
  explicit Chip(Air& radio) : air(radio) {}

  Air& air;

  // What survives.
  DeviceFlash flash;
  DeviceRtc memory;
  WakeReason reason = WakeReason::Reset;
  StartReason start = StartReason::None;  // of a real chip, after a reset
  PinLevels woken_by;

  // What doesn't.
  uint64_t started = 0;
  bool powered = true;
  bool radio = false;
  uint8_t channel = 0;
  bool low_power = false;
  std::optional<Sleep> asleep;
  bool restarting = false;

  int power_lost_at = kNever;  // the call that doesn't happen any more
  int calls = 0;
  int saves = 0;
  int failing_save = kNever;
  bool readable = true;
  bool keeps_rtc = true;
  int radio_starts = 0;
  bool radio_works = true;
  bool distorts = false;  // nobody understands what it sends at full power
  int distorted = 0;

  bool step() {
    if (powered && calls++ == power_lost_at) powered = false;
    return powered;
  }

  void reset(WakeReason why) {
    reason = why;
    started = air.now;
    powered = true;
    radio = false;
    channel = 0;
    low_power = false;
    air.to_device.clear();
    asleep.reset();
    restarting = false;
    power_lost_at = kNever;
  }

  Mac mac() override { return kDeviceMac; }
  uint64_t now_ms() override { return air.now - started; }
  WakeReason wake_reason() override { return reason; }
  StartReason start_reason() override { return start; }
  PinLevels wake_pins() override { return woken_by; }
  DeviceRtc take_rtc() override { return std::exchange(memory, DeviceRtc{}); }
  void keep_rtc(const DeviceRtc& rtc) override { memory = rtc; }
  bool has_rtc() override { return keeps_rtc; }
  void log(const char*) override {}

  std::optional<DeviceFlash> load() override {
    return readable ? std::optional(flash) : std::nullopt;
  }
  bool save(const DeviceFlash& next) override {
    if (!step()) return false;
    if (saves++ == failing_save) return false;
    flash = next;
    return true;
  }

  bool start_radio(bool) override {
    if (!step()) return false;
    ++radio_starts;
    return radio = radio_works;
  }
  void stop_radio() override { radio = false; }
  void set_channel(uint8_t next) override {
    if (step()) channel = next;
  }
  bool can_lower_power() override { return true; }
  void set_low_power(bool low) override {
    CHECK(radio);
    if (step()) low_power = low;
  }

  void send(const Frame& frame) override {
    if (!step()) return;
    CHECK(radio);
    CHECK(!restarting);
    const Result<Header> header = peek_header(frame.bytes);
    REQUIRE_OK(header);
    CHECK_EQ(header->seq.epoch, flash.epoch);  // committed first, and never an older one
    Bytes packet = frame.bytes;
    set_tries(packet, 0);  // the only difference between the copies of a packet
    const auto [at, fresh] =
        air.sent.emplace(std::pair(header->seq.epoch, header->seq.counter), packet);
    CHECK(fresh || at->second == packet);

    if (distorts && !low_power) {
      ++distorted;
      return;
    }
    if (!air.answers || channel != kHome) return;
    air.keep(air.bridge->receive(frame.bytes, RadioInfo{kDeviceMac, low_power ? -71 : -40}, air.now));
  }
  std::optional<HeardFrame> receive() override {
    CHECK(radio);
    if (!powered || air.to_device.empty()) return std::nullopt;
    HeardFrame frame{kBridgeMac, std::move(air.to_device.front())};
    air.to_device.pop_front();
    return frame;
  }

  void deep_sleep(const Sleep& sleep) override {
    CHECK(!radio);
    if (step()) asleep = sleep;
  }
  void restart() override { restarting = true; }
};

// A device with one entity of each sort. It starts again with every start().
struct Node {
  Air& air;
  Chip chip{air};
  bool stays_awake = false;
  std::string code;
  bool has_controls = true;
  bool live_log = false;
  std::vector<std::string> watched;
  uint16_t expire_after_s = 0;

  std::unique_ptr<DeviceDriver> driver;
  uint8_t temperature = 0, button = 0, relay = 0, level = 0, door = 0;
  std::vector<bool> relay_commands;
  std::vector<float> level_commands;
  std::vector<std::string> states;
  std::vector<Notice> notices;

  explicit Node(Air& a) : air(a) {}

  static Entity entity(EntityKind kind, const char* key) {
    Entity e;
    e.kind = kind;
    e.key = key;
    e.name = key;
    return e;
  }

  void start(WakeReason why = WakeReason::Reset, int power_lost_at = kNever) {
    chip.reset(why);
    chip.calls = 0;
    chip.power_lost_at = power_lost_at;
    DeviceOptions options;
    options.name = "Node";
    options.pairing_code = code;
    options.stays_awake = stays_awake;
    options.expire_after_s = expire_after_s;
    options.live_log = live_log;
    driver = std::make_unique<DeviceDriver>(chip, options);
    temperature = driver->add(entity(EntityKind::Sensor, "temperature"));
    Entity e = entity(EntityKind::Event, "button");
    e.options = {"press", "hold"};
    button = driver->add(e);
    if (has_controls) {
      relay = driver->add(entity(EntityKind::Switch, "relay"), [this](const Value& value) {
        if (chip.step()) relay_commands.push_back(std::get<bool>(value));
      });
      e = entity(EntityKind::Number, "level");
      e.range = Range{0, 100, 1};
      level = driver->add(e, [this](const Value& value) {
        if (chip.step()) level_commands.push_back(std::get<float>(value));
        driver->set(level, 10);  // as far as this one goes
      });
    }
    door = driver->add(entity(EntityKind::BinarySensor, "door"));
    for (const std::string& path : watched) {
      driver->watch(path, [this, path](const std::optional<std::string>& state) {
        states.push_back(path + "=" + state.value_or("?"));
      });
    }
    driver->on_notice([this](Notice notice) { notices.push_back(notice); });
    driver->begin();
  }

  bool running() const { return chip.powered && !chip.asleep && !chip.restarting; }

  // Runs until the device sleeps, restarts, loses power or has nothing to do.
  uint32_t run(uint32_t limit_ms = 200000) {
    const uint64_t since = air.now;
    while (running() && air.now - since < limit_ms) {
      air.keep(air.bridge->tick(air.now));
      driver->loop();
      if (stays_awake && driver->idle()) break;
      ++air.now;
    }
    return static_cast<uint32_t>(air.now - since);
  }

  void pass(uint32_t ms) {
    for (uint32_t i = 0; i < ms; i += 5) {
      driver->loop();
      air.now += 5;
      air.keep(air.bridge->tick(air.now));
    }
  }

  void permit_join() { air.mqtt("espnow2mqtt/bridge/set/permit_join", "ON"); }

  // Pairs and goes to sleep.
  void pair() {
    permit_join();
    start();
    driver->set(temperature, 20);
    driver->sleep({60000, {}});
    run();
  }
};

using Strings = std::vector<std::string>;

}  // namespace

TEST(driver_pairs_a_new_device_by_itself_and_continues_after_deep_sleep) {
  Air air;
  Node node(air);
  node.pair();
  REQUIRE(node.chip.asleep.has_value());
  CHECK(node.notices == std::vector<Notice>{Notice::Paired});
  CHECK_EQ(air.state("temperature"), std::string("20"));
  CHECK_EQ(node.chip.asleep->ms, uint64_t{60000});

  const uint32_t epoch = node.chip.flash.epoch;
  const int saves = node.chip.saves;
  node.start(WakeReason::Timer);
  node.driver->set(node.temperature, 21.5);
  node.driver->fire(node.button, "hold");
  node.driver->sleep({60000, {WakePin{4, Pull::Up}, WakePin{5, Pull::Down}}});
  CHECK(node.run() < 100);
  REQUIRE(node.chip.asleep.has_value());
  CHECK_EQ(node.chip.asleep->pins.size(), size_t{2});
  CHECK_EQ(air.state("temperature"), std::string("21.5"));
  CHECK(air.on(kPrefix + "event/button") == Strings{"{\"event_type\":\"hold\"}"});
  CHECK_EQ(node.chip.flash.epoch, epoch);
  CHECK_EQ(node.chip.saves, saves);  // a wake costs no flash

  node.chip.woken_by.add(5, true);
  node.start(WakeReason::Pin);
  CHECK(node.driver->woke_on(5, true));
  CHECK(!node.driver->woke_on(5, false));
  CHECK(!node.driver->woke_on(4, true));
}

TEST(driver_finds_the_power_that_the_bridge_hears_and_keeps_it_in_deep_sleep) {
  Air air;
  Node node(air);
  node.chip.distorts = true;
  std::vector<std::string> lines;
  const auto wake = [&](WakeReason why, int temperature) {
    node.start(why);
    node.driver->on_log([&](const char* text) {
      if (std::string(text).find("power") != std::string::npos) lines.push_back(text);
    });
    node.chip.distorted = 0;
    node.driver->set(node.temperature, temperature);
    node.driver->sleep({60000, {}});
    const uint32_t took = node.run();
    CHECK(node.chip.asleep.has_value());
    CHECK_EQ(air.state("temperature"), std::to_string(temperature));
    return took;
  };
  node.permit_join();
  CHECK(wake(WakeReason::Reset, 20) < 6000);
  CHECK(node.notices == std::vector<Notice>{Notice::Paired});
  wake(WakeReason::Timer, 21);
  CHECK_EQ(lines.size(), size_t{1});

  CHECK(wake(WakeReason::Timer, 22) < 100);
  CHECK_EQ(node.chip.distorted, 0);
  CHECK_EQ(lines.size(), size_t{1});  // not after every sleep

  // A reset forgets it, so a board that was repaired is not stuck
  CHECK(wake(WakeReason::Reset, 23) < 1000);
  CHECK(node.chip.distorted > 0);
}

TEST(driver_says_that_a_door_or_an_alarm_needs_a_pairing_code) {
  const auto warns = [](EntityKind kind, const char* device_class, const char* code) {
    Air air;
    Chip chip(air);
    DeviceOptions options;
    options.name = "Node";
    options.stays_awake = true;
    options.pairing_code = code;
    DeviceDriver driver(chip, options);
    Entity entity = Node::entity(kind, "one");
    entity.device_class = device_class;
    if (kind == EntityKind::AlarmPanel) entity.options = {"arm_away"};
    driver.add(entity, [](const Value&) {});
    int lines = 0;
    driver.on_log([&](const char* text) {
      if (std::string(text).find("give it a pairing_code") != std::string::npos) ++lines;
    });
    CHECK(driver.begin());
    return lines == 1;
  };
  CHECK(warns(EntityKind::Lock, "", ""));
  CHECK(warns(EntityKind::Cover, "garage", ""));
  CHECK(warns(EntityKind::AlarmPanel, "", ""));
  CHECK(!warns(EntityKind::Switch, "", ""));
  CHECK(!warns(EntityKind::AlarmPanel, "", "a-long-pairing-code"));
}

TEST(driver_says_that_values_expire_before_the_next_report) {
  const auto lines_about_sleep = [](uint16_t expire_after_s, uint64_t ms) {
    Air air;
    Node node(air);
    node.expire_after_s = expire_after_s;
    node.start();
    int lines = 0;
    node.driver->on_log([&](const char* text) {
      if (std::string(text).find("expire_after_s") != std::string::npos) ++lines;
    });
    for (int i = 0; i < 3; ++i) node.driver->sleep({ms, {}});
    return lines;
  };
  CHECK_EQ(lines_about_sleep(60, 60000), 1);
  CHECK_EQ(lines_about_sleep(60, 0), 1);  // only a pin wakes it
  CHECK_EQ(lines_about_sleep(120, 60000), 0);
  CHECK_EQ(lines_about_sleep(0, 60000), 0);
}

TEST(driver_says_that_an_entity_comes_too_late) {
  Air air;
  Node node(air);
  node.start();
  std::string line;
  node.driver->on_log([&](const char* text) { line = text; });
  const uint8_t late = node.driver->add(Node::entity(EntityKind::Sensor, "late"));
  CHECK(line.find("before begin()") != std::string::npos);
  CHECK(!node.driver->set(late, 1));
}

// How long a device that sleeps waits for its next try, in ms. 0 if it doesn't.
uint64_t pause_of(const Node& node) {
  if (node.chip.restarting || !node.chip.asleep) return 0;
  return node.chip.asleep->ms;
}

TEST(driver_sends_nothing_and_starts_again_when_the_flash_fails) {
  for (const bool stays_awake : {true, false}) {
    Air air;
    Node node(air);
    node.stays_awake = stays_awake;
    node.chip.failing_save = 0;
    node.permit_join();
    node.start();
    node.run();
    CHECK(stays_awake ? node.chip.restarting : pause_of(node) == 1000);
    CHECK(stays_awake || !node.chip.radio);
    CHECK(air.sent.empty());

    // A flash that can't be read must not look like a new device.
    Node unreadable(air);
    unreadable.stays_awake = stays_awake;
    unreadable.chip.readable = false;
    unreadable.start();
    unreadable.run();
    CHECK(stays_awake ? unreadable.chip.restarting : pause_of(unreadable) == 1000);
    CHECK(air.sent.empty());
  }
}

// It would otherwise be awake until its battery is empty.
TEST(driver_on_a_battery_waits_longer_after_each_start_that_fails) {
  Air air;
  Node node(air);
  node.chip.readable = false;
  node.start();
  CHECK_EQ(pause_of(node), 1000u);
  const uint64_t pauses[] = {1000, 1000, 60 * 1000, 10 * 60 * 1000, 60 * 60 * 1000, 60 * 60 * 1000};
  for (const uint64_t pause : pauses) {
    node.start(WakeReason::Timer);
    CHECK_EQ(pause_of(node), pause);
  }
  // A reset or the power gives it the short waits again
  node.start();
  CHECK_EQ(pause_of(node), 1000u);

  // When the flash works again, the device goes on like after a restart: a new one pairs
  node.chip.readable = true;
  node.permit_join();
  node.start(WakeReason::Timer);
  node.driver->set(node.temperature, 20);
  node.driver->sleep({60000, {}});
  node.run();
  CHECK(node.chip.flash.paired != 0);
  CHECK_EQ(pause_of(node), 60000u);
  CHECK_EQ(air.state("temperature"), "20");

  // And the count starts over. Here the radio fails, with a pin that also wakes the device
  node.chip.radio_works = false;
  for (const uint64_t pause : {1000, 1000, 1000, 60 * 1000}) {
    node.start(WakeReason::Timer);
    node.driver->sleep({60000, {WakePin{4, Pull::Up}}});
    node.driver->set(node.temperature, 21);
    node.run();
    CHECK_EQ(pause_of(node), uint64_t(pause));
    CHECK_EQ(node.chip.asleep->pins.size(), size_t{1});
  }
  node.chip.radio_works = true;
  node.start(WakeReason::Pin);
  node.driver->sleep({60000, {}});
  node.driver->set(node.temperature, 22);
  node.run();
  CHECK_EQ(air.state("temperature"), "22");
  CHECK_EQ(pause_of(node), 60000u);
}

TEST(driver_without_rtc_memory_waits_a_minute_after_a_start_that_fails) {
  Air air;
  Node node(air);
  node.chip.keeps_rtc = false;
  node.chip.readable = false;
  node.start();
  CHECK_EQ(pause_of(node), 60000u);
  node.start(WakeReason::Timer);
  CHECK_EQ(pause_of(node), 60000u);
}

TEST(driver_does_not_obey_a_command_that_it_could_not_save) {
  Air air;
  Node node(air);
  node.pair();
  air.mqtt(kPrefix + "set/relay", "ON");
  node.chip.failing_save = node.chip.saves;
  node.start(WakeReason::Timer);
  node.driver->sleep({60000, {}});
  node.run();
  CHECK_EQ(pause_of(node), 1000u);
  CHECK(node.relay_commands.empty());

  node.start();
  node.driver->sleep({60000, {}});
  node.run();
  CHECK(node.relay_commands == std::vector<bool>{true});
  CHECK_EQ(air.state("relay"), std::string("ON"));
}

// The chip's send() checks that no nonce repeats and that its epoch is in flash.
TEST(driver_survives_a_power_loss_at_every_call) {
  int interrupted = 0, call_lost = 0, call_twice = 0, command_lost = 0, command_twice = 0;
  for (int at = 0;; ++at) {
    Air air;
    Node node(air);
    node.pair();
    air.mqtt(kPrefix + "set/relay", "ON");
    air.mqtt(kPrefix + "set/level", "70");
    // A cold boot, which has more to save than a wake.
    node.start(at % 2 ? WakeReason::Timer : WakeReason::Reset, at / 2);
    node.driver->set(node.temperature, 1);
    node.driver->call({"script.once", "", ""});
    node.driver->sleep({60000, {}});
    node.run();
    const bool cut = !node.chip.powered;
    interrupted += cut;

    for (int again = 0; again < 2; ++again) {
      // The bootloader clears RTC memory after a power loss. The driver must not rely on it.
      node.start(cut && again == 0 ? WakeReason::Reset : WakeReason::Timer);
      node.driver->set(node.temperature, 2 + again);
      node.driver->sleep({60000, {}});
      node.run();
      CHECK(node.chip.asleep.has_value());
      CHECK_EQ(air.state("temperature"), std::to_string(2 + again));
    }

    const size_t calls = air.on(kPrefix + "call").size();
    call_lost += calls == 0;
    call_twice += calls > 1;
    command_lost += node.relay_commands.empty();
    command_twice += node.relay_commands.size() > 1 || node.level_commands.size() > 1;
    if (!cut) {
      CHECK_EQ(calls, size_t{1});
      CHECK_EQ(node.relay_commands.size(), size_t{1});
    }
    if (!cut && at % 2) break;
  }
  CHECK(interrupted > 20);
  CHECK(call_lost > 0);  // or the power loss came too late to matter
  CHECK(command_lost > 0);
  CHECK_EQ(call_twice, 0);
  CHECK_EQ(command_twice, 0);
}

TEST(driver_boots_when_the_rtc_memory_is_damaged) {
  Air air;
  Node node(air);
  node.pair();
  for (size_t bit = 0; bit < 8 * sizeof(DeviceRtc); bit += 7) {
    const uint32_t epoch = node.chip.flash.epoch;
    reinterpret_cast<uint8_t*>(&node.chip.memory)[bit / 8] ^= 1 << bit % 8;
    node.start(WakeReason::Timer);
    node.driver->set(node.temperature, static_cast<int>(bit));
    node.driver->sleep({60000, {}});
    node.run();
    CHECK(node.chip.asleep.has_value());
    CHECK_EQ(node.chip.flash.epoch, epoch + 1);
    CHECK_EQ(air.state("temperature"), std::to_string(bit));
  }
}

TEST(driver_does_not_trust_the_rtc_memory_after_a_reset) {
  Air air;
  Node node(air);
  node.pair();
  const uint32_t epoch = node.chip.flash.epoch;
  node.start(WakeReason::Reset);
  node.run(100);
  CHECK_EQ(node.chip.flash.epoch, epoch + 1);
}

// What Home Assistant heard about the starts of the device, in order
std::vector<std::string> starts(const Air& air) {
  std::vector<std::string> all;
  for (const std::string& message : air.on(kPrefix + "diagnostics")) {
    const size_t at = message.find("\"start\":\"");
    if (at != std::string::npos) all.push_back(message.substr(at + 9, message.find('"', at + 9) - at - 9));
  }
  return all;
}

TEST(driver_says_once_why_a_sleeping_device_started) {
  Air air;
  Node node(air);
  node.pair();
  const auto wake = [&](WakeReason why, StartReason start) {
    air.now += 10 * 60000;
    node.chip.start = start;
    node.start(why);
    node.driver->set(node.temperature, 20);
    node.driver->sleep({10 * 60000, {}});
    node.run();
    CHECK(node.chip.asleep.has_value());
  };
  // It crashed in its sleep or while it was awake, and says so in the same wake
  wake(WakeReason::Reset, StartReason::Crash);
  CHECK(starts(air) == (std::vector<std::string>{"crash"}));
  // A wake from deep sleep is no start, whatever the chip says
  wake(WakeReason::Timer, StartReason::Crash);
  wake(WakeReason::Pin, StartReason::Power);
  CHECK(starts(air) == (std::vector<std::string>{"crash"}));

  // A new battery, or a timer that gives it power for every report
  wake(WakeReason::Reset, StartReason::Power);
  // Its reset button is how somebody wakes it by hand
  wake(WakeReason::Reset, StartReason::Reset);
  // A chip that doesn't know
  wake(WakeReason::Reset, StartReason::None);
  CHECK(starts(air) == (std::vector<std::string>{"crash"}));
  wake(WakeReason::Reset, StartReason::Brownout);
  CHECK(starts(air) == (std::vector<std::string>{"crash", "brownout"}));
}

TEST(driver_keeps_the_reason_for_a_start_until_the_bridge_has_heard_it) {
  Air air;
  Node node(air);
  node.pair();
  // The bridge is out of reach when the device comes back from a watchdog reset
  node.chip.start = StartReason::Watchdog;
  air.answers = false;
  node.start(WakeReason::Reset);
  node.driver->set(node.temperature, 20);
  node.driver->sleep({60000, {}});
  node.run();
  REQUIRE(node.chip.asleep.has_value());
  CHECK(starts(air).empty());

  // It says so after its next wake, which is no start itself
  air.answers = true;
  node.chip.start = StartReason::None;
  for (int i = 0; i < 2; ++i) {
    air.now += 60000;
    node.start(WakeReason::Timer);
    node.driver->set(node.temperature, 21 + i);
    node.driver->sleep({60000, {}});
    node.run();
    REQUIRE(node.chip.asleep.has_value());
    CHECK(starts(air) == (std::vector<std::string>{"watchdog"}));
  }
}

TEST(driver_says_why_a_device_that_is_always_on_started) {
  Air air;
  Node node(air);
  node.stays_awake = true;
  node.permit_join();
  node.start();
  node.run();
  CHECK(starts(air).empty());  // the chip of this test gave no reason
  const size_t before = air.on(kPrefix + "diagnostics").size();
  node.chip.start = StartReason::Reset;
  node.start(WakeReason::Reset);
  node.run();
  node.pass(1000);
  // Right after the first answer, and not with the Hello a minute later
  CHECK(starts(air) == (std::vector<std::string>{"reset"}));
  node.pass(3 * 60000);
  CHECK(starts(air) == (std::vector<std::string>{"reset"}));
  CHECK(air.on(kPrefix + "diagnostics").size() > before + 1);
}

std::string last_line(const Air& air) {
  const Strings log = air.on(kPrefix + "log");
  return log.empty() ? "(nothing)" : log.back();
}

TEST(driver_says_a_warning_of_a_sleeping_device_once) {
  Air air;
  Node node(air);
  node.pair();
  // How many lines Home Assistant has after a wake with these warnings, and how many packets it took
  size_t packets = 0;
  const auto wake = [&](const Strings& warnings) {
    air.now += 10 * 60000;
    const size_t before = air.sent.size();
    node.start(WakeReason::Timer);
    for (const std::string& warning : warnings) node.driver->warn(warning);
    node.driver->set(node.temperature, 20);
    node.driver->sleep({10 * 60000, {}});
    node.run();
    CHECK(node.chip.asleep.has_value());
    packets = air.sent.size() - before;
    return air.on(kPrefix + "log").size();
  };
  // Wakes that tell the time awake take a packet more, so first get past these
  for (int i = 0; i < 16; ++i) wake({});
  CHECK(wake({}) == 0);
  CHECK_EQ(packets, 1u);
  CHECK(wake({"No answer from the sensor"}) == 1);
  CHECK_EQ(packets, 2u);
  CHECK_EQ(last_line(air),
           std::string(R"({"level":"warning","text":"No answer from the sensor"})"));
  // The same in the next wakes is no news, and takes no packet
  CHECK(wake({"No answer from the sensor"}) == 1);
  CHECK_EQ(packets, 1u);
  CHECK(wake({"No answer from the sensor", "No answer from the sensor"}) == 1);
  CHECK_EQ(packets, 1u);
  // Another one next to it, in one packet with whatever else is new
  CHECK(wake({"No answer from the sensor", "The battery is low", "The display is gone"}) == 3);
  CHECK_EQ(packets, 2u);
  CHECK(wake({"The display is gone", "No answer from the sensor", "The battery is low"}) == 3);
  CHECK_EQ(packets, 1u);
  // It was fine for a wake, and then it comes back
  CHECK(wake({"The battery is low"}) == 3);
  CHECK(wake({}) == 3);
  CHECK(wake({"No answer from the sensor"}) == 4);
  CHECK(wake({"The battery is low"}) == 5);
  // An error with the same text is another line
  node.start(WakeReason::Timer);
  node.driver->error("The battery is low");
  node.driver->set(node.temperature, 21);
  node.driver->sleep({10 * 60000, {}});
  node.run();
  CHECK_EQ(last_line(air),
           std::string(R"({"level":"error","text":"The battery is low"})"));
}

TEST(driver_says_a_warning_of_a_sleeping_device_that_has_nothing_else_to_say) {
  Air air;
  Node node(air);
  node.pair();
  air.now += 60000;
  node.start(WakeReason::Timer);
  node.driver->warn("The door sensor is gone");
  node.driver->sleep({60000, {}});
  node.run();
  REQUIRE(node.chip.asleep.has_value());
  CHECK(air.on(kPrefix + "log").size() == 1);

  // A long line is cut, at a whole character
  air.now += 60000;
  node.start(WakeReason::Timer);
  node.driver->warn(std::string(118, 'a') + "\xC3\xA4\xC3\xA4");
  node.driver->warn("");
  node.driver->sleep({60000, {}});
  node.run();
  REQUIRE(air.on(kPrefix + "log").size() == 2);
  CHECK_EQ(last_line(air),
           R"({"level":"warning","text":")" + std::string(118, 'a') + "\xC3\xA4\"}");
}

TEST(driver_sleeps_with_a_warning_that_the_bridge_didnt_get) {
  Air air;
  Node node(air);
  node.pair();
  air.answers = false;
  air.now += 60000;
  node.start(WakeReason::Timer);
  node.driver->set(node.temperature, 22);
  node.driver->sleep({60000, {}});
  // Something that warns whenever the bridge doesn't answer
  const size_t before = air.sent.size();
  const uint64_t since = air.now;
  for (int i = 0; i < 2000 && node.running(); ++i) {
    node.driver->warn("No answer " + std::to_string(i / 100));
    node.pass(50);
  }
  REQUIRE(node.chip.asleep.has_value());
  CHECK(air.sent.size() - before <= 2);
  CHECK(air.now - since < 30000);

  // The next wake says what it has then
  air.answers = true;
  air.now += 60000;
  node.start(WakeReason::Timer);
  node.driver->warn("The sensor is gone");
  node.driver->set(node.temperature, 23);
  node.driver->sleep({60000, {}});
  node.run();
  CHECK_EQ(last_line(air), std::string(R"({"level":"warning","text":"The sensor is gone"})"));
  CHECK(air.on(kPrefix + "log").size() == 1);
}

TEST(driver_keeps_a_warning_while_the_bridge_is_away_from_a_device_that_is_always_on) {
  Air air;
  Node node(air);
  node.stays_awake = true;
  node.permit_join();
  node.start();
  node.run();
  node.pass(2 * 60000);
  CHECK(air.on(kPrefix + "log").empty());

  // With the next Hello, which is a minute away at most
  node.driver->warn("No answer from the sensor");
  node.pass(61000);
  CHECK(air.on(kPrefix + "log").size() == 1);
  // The same line again and again says nothing new for an hour
  for (int i = 0; i < 30; ++i) {
    node.driver->warn("No answer from the sensor");
    node.pass(60000);
  }
  CHECK(air.on(kPrefix + "log").size() == 1);
  node.pass(31 * 60000);
  node.driver->warn("No answer from the sensor");
  node.pass(61000);
  CHECK(air.on(kPrefix + "log").size() == 2);

  // Of many lines the last ones stay, until the bridge is back
  air.answers = false;
  for (int i = 0; i < 6; ++i) node.driver->error("Problem " + std::to_string(i));
  node.pass(3 * 60000);
  CHECK(air.on(kPrefix + "log").size() == 2);
  air.answers = true;
  node.pass(3 * 60000);
  const Strings log = air.on(kPrefix + "log");
  REQUIRE(log.size() == 6);
  CHECK_EQ(log[2], std::string(R"({"level":"error","text":"Problem 2"})"));
  CHECK_EQ(log[5], std::string(R"({"level":"error","text":"Problem 5"})"));
}

TEST(driver_doesnt_lose_a_warning_that_comes_while_a_hello_waits_for_its_answer) {
  for (const bool live : {false, true}) {
    Air air;
    Node node(air);
    node.stays_awake = node.live_log = true;
    node.permit_join();
    node.start();
    node.run();
    node.pass(2 * 60000);
    if (live) {
      air.mqtt(kPrefix + "set/live_log", "ON");
      while (!node.driver->live_log()) node.pass(5);
      node.pass(10 * 60000 - 50);
    }

    // The Hello has these four, and the bridge gets it only when it is sent again
    air.answers = false;
    for (int i = 0; i < 4; ++i) {
      node.driver->log(live ? LogLevel::Info : LogLevel::Error, std::to_string(i));
    }
    const size_t sent = air.sent.size();
    while (air.sent.size() == sent) node.pass(5);
    CHECK_EQ(node.driver->live_log(), live);
    while (node.driver->live_log()) node.pass(5);  // it ends in the meantime
    node.driver->warn("New");
    air.answers = true;
    node.pass(2 * 60000);
    const Strings log = air.on(kPrefix + "log");
    CHECK(std::count(log.begin(), log.end(), R"({"level":"warning","text":"New"})") == 1);
  }
}

TEST(driver_says_none_of_many_warnings_again_within_an_hour) {
  Air air;
  Node node(air);
  node.stays_awake = true;
  node.permit_join();
  node.start();
  node.run();
  node.pass(5000);
  // As with several sensors that don't answer
  for (int minute = 0; minute < 50; ++minute) {
    for (int i = 0; i < 8; ++i) node.driver->warn("No answer from sensor " + std::to_string(i));
    node.pass(60000);
  }
  CHECK_EQ(air.on(kPrefix + "log").size(), size_t{8});
}

TEST(driver_sends_every_line_while_the_live_log_is_on) {
  Air air;
  Node node(air);
  node.stays_awake = true;
  node.live_log = true;
  node.permit_join();
  node.start();
  node.run();
  node.pass(5000);
  const auto log = [&] { return air.on(kPrefix + "log"); };
  const auto line = [](const char* level, const std::string& text) {
    return std::string(R"({"level":")") + level + R"(","text":")" + text + "\"}";
  };
  const auto is_live = [&] {
    const Strings states = air.on(kPrefix + "state/live_log");
    return states.empty() ? std::string("(nothing)") : states.back();
  };
  // The switch is there and off, and what is for a cable stays on the device
  CHECK_EQ(is_live(), std::string("OFF"));
  CHECK(!node.driver->live_log());
  node.driver->info("Started");
  node.driver->debug("Reading 21.5");
  node.pass(61000);
  CHECK(log().empty());

  air.mqtt(kPrefix + "set/live_log", "ON");
  node.pass(3000);
  CHECK(node.driver->live_log());
  CHECK_EQ(is_live(), std::string("ON"));
  // Within a second, in the order of the device, and the same line as often as the device says it
  node.driver->info("Started");
  node.driver->debug("Reading 21.5");
  node.driver->warn("No answer");
  node.driver->warn("No answer");
  node.driver->error("Gone");
  node.pass(1000);
  CHECK(log() == (Strings{line("info", "Started"), line("debug", "Reading 21.5"),
                         line("warning", "No answer"), line("warning", "No answer"),
                         line("error", "Gone")}));

  // Long lines don't fit into one packet together. None of them loses its end for that.
  const std::string wide(70, 'w');
  for (const char* number : {"1 ", "2 ", "3 "}) node.driver->info(number + wide);
  node.pass(2000);
  const Strings long_ones = log();
  REQUIRE(long_ones.size() == 8);
  CHECK_EQ(long_ones[5], line("info", "1 " + wide));
  CHECK_EQ(long_ones[6], line("info", "2 " + wide));
  CHECK_EQ(long_ones[7], line("info", "3 " + wide));

  // More than it can keep: it says how many are missing, where they are missing
  for (int i = 0; i < 40; ++i) node.driver->debug("Burst " + std::to_string(i));
  node.pass(5000);
  node.driver->debug("After");
  node.pass(1000);
  Strings all = log();
  all.erase(all.begin() + 5, all.begin() + 8);  // the long ones
  REQUIRE(all.size() == 5 + kMaxLiveLines + 2);
  CHECK_EQ(all[5], line("debug", "Burst 0"));
  CHECK_EQ(all[5 + kMaxLiveLines - 1], line("debug", "Burst " + std::to_string(kMaxLiveLines - 1)));
  CHECK_EQ(all[5 + kMaxLiveLines],
           line("info", std::to_string(40 - kMaxLiveLines) + " lines left out"));
  CHECK_EQ(all.back(), line("debug", "After"));

  // Off again
  air.mqtt(kPrefix + "set/live_log", "OFF");
  node.pass(3000);
  CHECK(!node.driver->live_log());
  node.driver->debug("Reading 21.6");
  node.pass(61000);
  CHECK(log().size() == all.size() + 3);

  // It ends by itself, because a page that was closed doesn't turn it off
  air.mqtt(kPrefix + "set/live_log", "ON");
  node.pass(9 * 60000);
  CHECK(node.driver->live_log());
  node.pass(2 * 60000);
  CHECK(!node.driver->live_log());
  CHECK_EQ(is_live(), std::string("OFF"));
  // And a warning from then is told once an hour again
  node.driver->warn("No answer");
  node.pass(61000);
  node.driver->warn("No answer");
  node.pass(61000);
  CHECK(log().size() == all.size() + 3 + 1);
}

TEST(driver_has_no_live_log_on_a_device_that_sleeps) {
  Air air;
  Node node(air);
  node.live_log = true;
  node.pair();
  CHECK(air.on(kPrefix + "state/live_log").empty());
  CHECK(!node.driver->live_log());
}

TEST(driver_says_after_some_wakes_how_long_it_was_awake) {
  for (const bool has_controls : {false, true}) {
    Air air;
    Node node(air);
    node.has_controls = has_controls;
    node.pair();
    const auto told = [&] {
      std::vector<int> wakes;  // the ones after which Home Assistant got something new
      size_t before = air.on(kPrefix + "diagnostics").size();
      for (int i = 1; i <= 48; ++i) {
        air.now += 10 * 60000;
        node.start(WakeReason::Timer);
        node.pass(200);  // a slow sensor
        node.driver->set(node.temperature, i);
        node.driver->sleep({10 * 60000, {}});
        node.run();
        CHECK(node.chip.asleep.has_value());
        const size_t after = air.on(kPrefix + "diagnostics").size();
        if (after - before == 2) wakes.push_back(i);
        before = after;
      }
      return wakes;
    };
    // The one that tells it knows only about the wakes before it
    CHECK(told() == (std::vector<int>{2, 4, 8, 16, 32, 48}));
    const std::string last = air.on(kPrefix + "diagnostics").back();
    CHECK(last.find(R"("awake_ms":20)") != std::string::npos);
    CHECK(last.find(R"("wakes_every_s":600)") != std::string::npos);

    // After a reset it starts again, and leaves out the time until its first sleep
    node.start(WakeReason::Reset);
    node.pass(30000);
    node.driver->sleep({60000, {}});
    node.run();
    CHECK(told() == (std::vector<int>{2, 4, 8, 16, 32, 48}));
    CHECK(air.on(kPrefix + "diagnostics").back().find(R"("awake_ms":20)") != std::string::npos);
  }
}

TEST(driver_sleeps_only_when_everything_is_done) {
  Air air;
  Node node(air);
  node.pair();
  air.mqtt(kPrefix + "set/relay", "ON");
  node.start(WakeReason::Timer);
  for (int i = 0; i < 5; ++i) {
    node.driver->call({"script.step", "", "{\"n\":" + std::to_string(i) + "}"});
  }
  node.driver->sleep({60000, {}});

  air.answers = false;
  for (int i = 0; i < 200; ++i, ++air.now) node.driver->loop();
  CHECK(!node.chip.asleep.has_value());

  air.answers = true;
  node.run();
  CHECK(node.chip.asleep.has_value());
  CHECK_EQ(air.on(kPrefix + "call").size(), size_t{5});
  CHECK(node.relay_commands == std::vector<bool>{true});
  CHECK_EQ(air.state("relay"), std::string("ON"));
}

TEST(driver_sleeps_soon_when_the_bridge_is_gone) {
  Air air;
  Node node(air);
  node.pair();
  air.answers = false;
  node.start(WakeReason::Timer);
  node.driver->set(node.temperature, 1);
  node.driver->sleep({60000, {}});
  CHECK(node.run() < 3500);
  CHECK(node.chip.asleep.has_value());
  CHECK(node.notices.back() == Notice::GaveUp);

  node.start(WakeReason::Timer);
  node.driver->set(node.temperature, 2);
  node.driver->sleep({60000, {}});
  CHECK(node.run() < 500);  // no second search right away
}

TEST(driver_wakes_sooner_if_a_value_did_not_arrive) {
  Air air;
  Node node(air);
  node.pair();
  const uint64_t minute = 60000, day = 24 * 60 * minute;
  const auto wake = [&](uint64_t ms) {
    node.start(WakeReason::Timer);
    node.driver->set(node.temperature, static_cast<float>(air.now % 100));
    node.driver->sleep({ms, {WakePin{4, Pull::Up}}});
    node.run();
    const Sleep asleep = node.chip.asleep.value_or(Sleep{});
    CHECK_EQ(asleep.pins.size(), size_t{1});
    return asleep.ms / minute;
  };
  CHECK_EQ(wake(day), day / minute);
  air.answers = false;
  for (const uint64_t expected : {1, 2, 4, 8, 16}) CHECK_EQ(wake(day), expected);
  CHECK_EQ(wake(20 * minute), uint64_t{20});  // never longer than it wants
  CHECK_EQ(wake(0), uint64_t{0});             // only a pin wakes it
  for (int i = 0; i < 20; ++i) wake(60 * day);
  CHECK_EQ(wake(60 * day), uint64_t{1} << 15);

  air.answers = true;
  CHECK_EQ(wake(day), day / minute);
  air.answers = false;
  CHECK_EQ(wake(day), uint64_t{1});

  node.chip.keeps_rtc = false;  // it can't count
  CHECK_EQ(wake(day), day / minute);
}

TEST(driver_does_not_wake_sooner_for_an_event_that_is_over) {
  Air air;
  Node node(air);
  node.pair();
  air.answers = false;
  node.start(WakeReason::Pin);
  node.driver->call({"script.step", "", "{}"});
  node.driver->sleep({6 * 60 * 60000, {}});
  node.run();
  REQUIRE(node.chip.asleep.has_value());
  CHECK_EQ(node.chip.asleep->ms, uint64_t{6 * 60 * 60000});
}

TEST(driver_picks_up_commands_without_anything_to_report) {
  Air air;
  Node node(air);
  node.pair();
  air.mqtt(kPrefix + "set/relay", "ON");
  node.start(WakeReason::Timer);
  node.driver->sleep({60000, {}});
  node.run();
  CHECK(node.relay_commands == std::vector<bool>{true});
}

TEST(driver_without_controls_wakes_without_the_radio) {
  Air air;
  Node node(air);
  node.has_controls = false;
  node.pair();
  const int starts = node.chip.radio_starts;
  node.start(WakeReason::Pin);
  node.driver->sleep({60000, {}});
  CHECK(node.run() < 5);
  CHECK(node.chip.asleep.has_value());
  CHECK_EQ(node.chip.radio_starts, starts);
}

TEST(driver_reports_a_command_or_what_the_handler_made_of_it) {
  Air air;
  Node node(air);
  node.stays_awake = true;
  node.permit_join();
  node.start();
  node.run();
  node.pass(100);
  air.mqtt(kPrefix + "set/relay", "ON");
  air.mqtt(kPrefix + "set/level", "70");
  node.pass(1500);
  CHECK(node.relay_commands == std::vector<bool>{true});
  CHECK(node.level_commands == std::vector<float>{70});
  CHECK_EQ(air.state("relay"), std::string("ON"));
  CHECK_EQ(air.state("level"), std::string("10"));

  // The report is not a command: nothing comes back.
  const size_t messages = air.on(kPrefix + "state").size();
  node.pass(10000);
  CHECK_EQ(air.on(kPrefix + "state").size(), messages);
  CHECK_EQ(node.relay_commands.size(), size_t{1});
}

TEST(driver_hands_over_a_choice_and_a_text) {
  Air air;
  Chip chip(air);
  DeviceOptions options;
  options.name = "Node";
  options.stays_awake = true;
  DeviceDriver driver(chip, options);
  std::vector<uint8_t> modes;
  Strings messages;
  Entity mode = Node::entity(EntityKind::Select, "mode");
  mode.options = {"eco", "comfort"};
  driver.add(mode, [&](const Value& value) { modes.push_back(std::get<EnumIndex>(value).index); });
  Entity message = Node::entity(EntityKind::Text, "message");
  message.range = Range{0, 20, 1};
  driver.add(message, [&](const Value& value) { messages.push_back(std::get<std::string>(value)); });
  auto run = [&] {
    for (int i = 0; i < 2000; ++i) {
      driver.loop();
      ++air.now;
      air.keep(air.bridge->tick(air.now));
    }
  };
  air.mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  driver.begin();
  driver.sleep({60000, {}});  // refused, because the radio has to stay on
  run();
  CHECK(!chip.asleep);
  air.mqtt(kPrefix + "set/mode", "comfort");
  air.mqtt(kPrefix + "set/mode", "party");
  air.mqtt(kPrefix + "set/message", "Hällo");
  run();
  CHECK(modes == std::vector<uint8_t>{1});
  CHECK(messages == Strings{"Hällo"});
  CHECK_EQ(air.state("mode"), std::string("comfort"));
  CHECK_EQ(air.state("message"), std::string("Hällo"));
}

TEST(driver_on_mains_power_looks_for_a_bridge_until_it_finds_one) {
  Air air;
  Node node(air);
  node.stays_awake = true;
  node.code = "right";
  node.start();
  node.pass(3 * kPairingMs);
  CHECK(!node.driver->paired());
  air.mqtt("espnow2mqtt/bridge/set/pairing_code", "wrong");
  node.permit_join();
  node.pass(2 * kPairingMs);
  CHECK(!node.driver->paired());
  CHECK(std::count(node.notices.begin(), node.notices.end(), Notice::WrongPairingCode) > 0);
  air.mqtt("espnow2mqtt/bridge/set/pairing_code", "right");
  node.permit_join();
  node.pass(kPairingMs);
  CHECK(node.driver->paired());
}

TEST(driver_waits_longer_after_each_search_with_a_wrong_code) {
  Air air;
  Node node(air);
  node.stays_awake = true;
  node.code = "204816";
  node.start();
  const auto open_with_another_code = [&] {
    air.mqtt("espnow2mqtt/bridge/set/pairing_code", "204817");
    node.permit_join();
  };
  for (const uint64_t wait_s : {30, 60, 120, 240, 480, 960, 1920, 3600, 3600}) {
    open_with_another_code();
    node.notices.clear();
    while (node.driver->pairing()) node.pass(5);
    CHECK(node.notices == std::vector<Notice>{Notice::WrongPairingCode});
    air.now += wait_s * 1000 - 1000;
    node.pass(500);
    CHECK(!node.driver->pairing());
    node.pass(1000);
    CHECK(node.driver->pairing());
  }

  open_with_another_code();
  while (node.driver->pairing()) node.pass(5);
  // Its button, or a restart, starts over at once
  node.driver->pair();
  CHECK(node.driver->pairing());
}

TEST(driver_on_mains_power_repeats_a_state_before_it_expires) {
  Air air;
  Node node(air);
  node.stays_awake = true;
  node.expire_after_s = 60;
  node.permit_join();
  node.start();
  node.driver->set(node.door, false);
  node.driver->set(node.temperature, 20);
  node.pass(5000);
  CHECK(air.on(kPrefix + "state/door") == Strings{"OFF"});
  node.driver->set(node.door, true);
  node.pass(20000);
  CHECK(air.on(kPrefix + "state/door") == (Strings{"OFF", "ON"}));

  node.pass(60000);
  CHECK(air.on(kPrefix + "state/door") == (Strings{"OFF", "ON", "ON", "ON"}));
  // One that measures would have reported by itself
  CHECK(air.on(kPrefix + "state/temperature") == Strings{"20"});
}

TEST(driver_on_mains_power_repeats_every_state_once_an_hour) {
  constexpr uint32_t kHour = 60 * 60 * 1000;
  for (const uint16_t expire_after_s : {0, 65535}) {
    Air air;
    Node node(air);
    node.stays_awake = true;
    node.expire_after_s = expire_after_s;
    node.permit_join();
    node.start();
    node.driver->set(node.door, true);
    node.driver->set(node.temperature, 20);
    node.driver->fire(node.button, "press");
    node.pass(5000);
    air.mqtt(kPrefix + "set/relay", "ON");
    node.pass(kHour - 10000);
    CHECK(air.on(kPrefix + "state/relay") == Strings{"ON"});

    // The broker has started again and knows nothing
    air.published.clear();
    node.pass(10000);
    CHECK(air.on(kPrefix + "state/relay") == Strings{"ON"});
    CHECK(air.on(kPrefix + "state/button").empty());
    // What expires has its own time
    const bool expires = expire_after_s > 0;
    CHECK(air.on(kPrefix + "state/door") == (expires ? Strings{} : Strings{"ON"}));
    CHECK(air.on(kPrefix + "state/temperature") == (expires ? Strings{} : Strings{"20"}));
    CHECK_EQ(node.relay_commands.size(), 1u);
  }
}

TEST(driver_on_mains_power_repeats_every_state_for_a_new_bridge) {
  for (const bool pairs_again : {false, true}) {
    Air air;
    Node node(air);
    node.stays_awake = true;
    node.permit_join();
    node.start();
    node.driver->set(node.door, true);
    node.driver->set(node.relay, true);
    node.driver->fire(node.button, "press");
    node.pass(60000);
    CHECK(air.on(kPrefix + "state/relay") == Strings{"ON"});

    // The old one can have confirmed them without MQTT, and forgets them with the device
    if (pairs_again) {
      air.mqtt(kPrefix + "set/e2m_forget", "PRESS");
      node.pass(1000);
      CHECK(!node.driver->paired());
      node.permit_join();
    } else {
      air.start_bridge();
    }
    air.published.clear();
    node.pass(60000);
    CHECK(air.on(kPrefix + "state/relay") == Strings{"ON"});
    CHECK(air.on(kPrefix + "state/door") == Strings{"ON"});
    CHECK(air.on(kPrefix + "state/button").empty());
  }
}

TEST(driver_on_mains_power_answers_as_often_as_somebody_wants_who_looks_for_a_place) {
  Air air;
  Node node(air);
  node.stays_awake = true;
  node.permit_join();
  node.start();
  node.pass(60000);
  const auto heard = [&](uint32_t ms) {
    air.published.clear();
    node.pass(ms);
    return air.on(kPrefix + "place").size();
  };
  CHECK_EQ(heard(20000), 0u);
  air.mqtt(kPrefix + "set/e2m_place", "ON");
  const size_t messages = heard(10000);
  CHECK(messages >= 18 && messages <= 21);
  CHECK(air.on(kPrefix + "place").back().find(R"("asked":10,"answers":10)") != std::string::npos);
  air.mqtt(kPrefix + "set/e2m_place", "SLOW");
  const size_t slow = heard(10000);
  CHECK(slow >= 9 && slow <= 11);
  air.mqtt(kPrefix + "set/e2m_place", "FAST");
  const size_t fast = heard(10000);
  CHECK(fast >= 38 && fast <= 41);

  // It walks out of range, and comes back
  air.answers = false;
  heard(5000);
  air.answers = true;
  air.mqtt(kPrefix + "set/e2m_place", "ON");
  CHECK(heard(3000) >= 3);
  CHECK(air.on(kPrefix + "place").back().find(R"("asked":10,"answers":10)") == std::string::npos);
  heard(20000);
  CHECK_EQ(heard(20000), 0u);  // nobody looks any more
}

TEST(driver_on_a_battery_looks_for_a_bridge_only_after_a_reset) {
  Air air;
  Node node(air);
  node.start();
  CHECK(node.driver->pairing());
  node.driver->sleep({60000, {}});
  CHECK(node.run() < kPairingMs + 1000);
  CHECK(!node.driver->pairing());
  REQUIRE(node.chip.asleep.has_value());

  const int starts = node.chip.radio_starts;
  node.start(WakeReason::Timer);
  node.driver->set(node.temperature, 1);
  node.driver->sleep({60000, {}});
  CHECK(node.run() < 5);
  CHECK(node.chip.asleep.has_value());
  CHECK_EQ(node.chip.radio_starts, starts);
}

TEST(driver_pairs_again_after_it_was_forgotten) {
  for (bool stays_awake : {true, false}) {
    Air air;
    Node node(air);
    node.stays_awake = stays_awake;
    node.permit_join();
    node.start();
    node.pass(20000);
    REQUIRE(node.driver->paired());
    air.mqtt("espnow2mqtt/" + mac_text(node.chip.mac()) + "/set/e2m_forget", "PRESS");
    if (!stays_awake) node.driver->set(node.temperature, 1);
    node.pass(1000);
    CHECK(!node.driver->paired());
    CHECK(node.notices.back() == Notice::Forgotten);
    CHECK_EQ(node.driver->pairing(), stays_awake);

    node.permit_join();
    if (!stays_awake) node.start();
    node.pass(20000);
    CHECK(node.driver->paired());
  }
}

TEST(driver_hands_out_states_and_later_changes) {
  Air air;
  Node node(air);
  node.stays_awake = true;
  node.watched = {"light.desk", "sun.sun", "light.desk"};
  node.permit_join();
  node.start();
  while (!node.driver->paired()) node.pass(5);
  node.pass(100);
  air.mqtt("statestream/light/desk/state", "on");
  node.pass(1500);
  std::sort(node.states.begin(), node.states.end());
  CHECK(node.states == Strings{"light.desk=on", "light.desk=on", "sun.sun=?"});
  node.states.clear();
  air.mqtt("statestream/light/desk/state", "off");
  node.pass(1500);
  CHECK(node.states == Strings{"light.desk=off", "light.desk=off"});
  node.pass(120000);  // it asks again every 50 s, and nothing has changed
  CHECK_EQ(node.states.size(), size_t{2});
}

TEST(driver_sends_every_scan_of_a_tag) {
  Air air;
  Chip chip(air);
  DeviceOptions options;
  options.name = "Node";
  options.stays_awake = true;
  DeviceDriver driver(chip, options);
  const uint8_t reader = driver.add(Node::entity(EntityKind::Tag, "reader"));
  const uint8_t level = driver.add(Node::entity(EntityKind::Sensor, "level"));
  CHECK(!driver.scan(reader, "04-A2"));  // not started
  auto run = [&](int ms) {
    for (int i = 0; i < ms; ++i) {
      driver.loop();
      ++air.now;
      air.keep(air.bridge->tick(air.now));
    }
  };
  air.mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  driver.begin();
  while (!driver.paired()) run(5);
  run(100);
  air.published.clear();
  CHECK(driver.scan(reader, "04-A2"));
  CHECK(driver.scan(reader, "04-A2"));
  CHECK(!driver.scan(reader, ""));
  CHECK(!driver.scan(reader, std::string(64, 'x')));
  CHECK(!driver.scan(level, "04-A2"));
  CHECK(!driver.set(reader, "04-A2"));
  CHECK(!driver.fire(reader, "04-A2"));
  run(2000);
  CHECK(air.on(kPrefix + "event/reader") == Strings(2, R"({"tag":"04-A2"})"));
}

TEST(driver_sends_and_hears_signals) {
  Air air;
  Chip chip(air);
  DeviceOptions options;
  options.name = "Node";
  options.stays_awake = true;
  DeviceDriver driver(chip, options);
  std::vector<Signal> sent;
  const uint8_t led = driver.add(Node::entity(EntityKind::InfraredEmitter, "led"), [&](const Value& value) {
    sent.push_back(signal_of(value).value_or(Signal{}));
  });
  const uint8_t eye = driver.add(Node::entity(EntityKind::InfraredReceiver, "eye"));
  auto run = [&](int ms) {
    for (int i = 0; i < ms; ++i) {
      driver.loop();
      ++air.now;
      air.keep(air.bridge->tick(air.now));
    }
  };
  air.mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  driver.begin();
  while (!driver.paired()) run(5);
  run(100);
  air.published.clear();

  // An air conditioner's, which needs several packets, and a short one right behind it
  Signal long_one{38000, {}};
  std::string text = "38000";
  for (int i = 0; i < 583; ++i) {
    long_one.timings.push_back(i % 2 == 0 ? 430 + i : -1300 - i);
    text += "," + std::to_string(long_one.timings.back());
  }
  air.mqtt(kPrefix + "set/led", text);
  air.mqtt(kPrefix + "set/led", "38000,9000,-4500,560");
  run(2000);
  REQUIRE(sent.size() == 2);
  CHECK(sent[0].timings == long_one.timings);
  CHECK_EQ(sent[1].timings.size(), 3u);

  CHECK(driver.hear(eye, long_one));
  CHECK(driver.hear(eye, {0, {500, -600, 700}}));
  CHECK(!driver.hear(eye, {}));
  CHECK(!driver.hear(led, long_one));
  CHECK(!driver.scan(eye, "04-A2"));
  run(2000);
  const Strings heard = air.on(kPrefix + "event/eye");
  REQUIRE(heard.size() == 2);
  CHECK(heard[0].size() > 583 * 4);
  CHECK_EQ(heard[1], std::string(R"({"timings":[500,-600,700]})"));
}

TEST(driver_sends_and_hears_radio_signals) {
  Air air;
  Chip chip(air);
  DeviceOptions options;
  options.name = "Node";
  options.stays_awake = true;
  DeviceDriver driver(chip, options);
  std::vector<RadioSignal> sent;
  const uint8_t sender =
      driver.add(Node::entity(EntityKind::RadioTransmitter, "sender"), [&](const Value& value) {
        sent.push_back(radio_signal_of(value).value_or(RadioSignal{}));
      });
  const uint8_t ear = driver.add(Node::entity(EntityKind::RadioReceiver, "ear"));
  const uint8_t eye = driver.add(Node::entity(EntityKind::InfraredReceiver, "eye"));
  auto run = [&](int ms) {
    for (int i = 0; i < ms; ++i) {
      driver.loop();
      ++air.now;
      air.keep(air.bridge->tick(air.now));
    }
  };
  air.mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  driver.begin();
  while (!driver.paired()) run(5);
  run(100);
  air.published.clear();

  air.mqtt(kPrefix + "set/sender", "OOK,433920000,8,350,-1050,350");
  run(1000);
  REQUIRE(sent.size() == 1);
  CHECK_EQ(sent[0].times, 8);
  CHECK(sent[0].timings == (std::vector<int32_t>{350, -1050, 350}));

  RadioSignal code;
  for (int i = 0; i < 50; ++i) code.timings.push_back(i % 2 == 0 ? 350 : -1050);
  CHECK(driver.hear_radio(ear, code));
  CHECK(!driver.hear_radio(ear, code));  // a repeat
  CHECK(!driver.hear_radio(ear, RadioSignal{0, Modulation::OnOff, 1, {350, -90}}));  // noise
  CHECK(!driver.hear_radio(ear, RadioSignal{}));
  CHECK(!driver.hear(ear, Signal{0, code.timings}));
  CHECK(!driver.hear_radio(eye, code));
  CHECK(!driver.hear_radio(sender, code));
  run(1000);
  CHECK(driver.hear_radio(ear, code));
  run(1000);
  CHECK_EQ(air.on(kPrefix + "event/ear").size(), 2u);
  CHECK(air.on(kPrefix + "event/eye").empty());
}

TEST(driver_of_an_alarm_checks_the_code_and_says_the_state) {
  Air air;
  Chip chip(air);
  DeviceOptions options;
  options.name = "Node";
  options.stays_awake = true;
  DeviceDriver driver(chip, options);
  Entity alarm = Node::entity(EntityKind::AlarmPanel, "alarm");
  alarm.options = {"arm_away", "code"};
  uint8_t id = 0;
  id = driver.add(alarm, [&](const Value& value) {
    const std::optional<AlarmCommand> command = parse_alarm_command(std::get<std::string>(value));
    REQUIRE(command.has_value());
    if (command->action == AlarmAction::ArmAway) driver.set(id, AlarmState::ArmedAway);
    if (command->action == AlarmAction::Disarm && command->code == "0042") {
      driver.set(id, AlarmState::Disarmed);
    }
  });
  Strings shown;
  driver.add(Node::entity(EntityKind::Notify, "display"),
             [&](const Value& value) { shown.push_back(std::get<std::string>(value)); });
  Strings run_with;
  Entity show = Node::entity(EntityKind::Action, "show");
  show.options = {"line:string", "seconds:int"};
  driver.add(show, [&](const Value& value) { run_with.push_back(std::get<std::string>(value)); });
  auto run = [&](int ms) {
    for (int i = 0; i < ms; ++i) {
      driver.loop();
      ++air.now;
      air.keep(air.bridge->tick(air.now));
    }
  };
  air.mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  driver.begin();
  while (!driver.paired()) run(5);
  driver.set(id, AlarmState::Disarmed);
  run(1500);
  air.mqtt(kPrefix + "set/alarm", "ARM_AWAY");
  run(1500);
  CHECK_EQ(air.state("alarm"), std::string("armed_away"));
  air.mqtt(kPrefix + "set/alarm", "DISARM 42");
  run(1500);
  CHECK_EQ(air.state("alarm"), std::string("armed_away"));
  air.mqtt(kPrefix + "set/alarm", "DISARM 0042");
  run(1500);
  CHECK_EQ(air.state("alarm"), std::string("disarmed"));

  const std::string story(700, 's');
  air.mqtt(kPrefix + "set/display", "Hi");
  air.mqtt(kPrefix + "set/display", story);
  run(2000);
  CHECK(shown == (Strings{"Hi", story}));

  // An action gets its values as they came, each of them, and nothing that doesn't fit
  const std::string hello = R"({"line": "Hello", "seconds": 5})";
  const std::string longer = R"({"seconds": 60, "line": ")" + std::string(300, 'l') + "\"}";
  air.mqtt(kPrefix + "set/show", hello);
  air.mqtt(kPrefix + "set/show", R"({"line": "Hello"})");
  air.mqtt(kPrefix + "set/show", longer);
  run(2000);
  CHECK(run_with == (Strings{hello, longer}));
  const Result<ActionValues> values = parse_action_values(run_with.front());
  REQUIRE_OK(values);
  CHECK(values->text("line") == std::string("Hello") && values->whole_number("seconds") == 5);
}

TEST(driver_that_is_only_there_says_so_after_each_sleep) {
  Air air;
  Chip chip(air);
  DeviceOptions options;
  options.name = "Node";
  auto start = [&](WakeReason reason) {
    chip.reason = reason;
    chip.asleep.reset();
    auto driver = std::make_unique<DeviceDriver>(chip, options);
    Entity keys = Node::entity(EntityKind::Presence, "keys");
    keys.range = Range{0, 60, 0};
    driver->add(keys);
    driver->begin();
    return driver;
  };
  auto run = [&](DeviceDriver& driver) {
    while (!chip.asleep) {
      driver.loop();
      ++air.now;
      air.keep(air.bridge->tick(air.now));
    }
  };
  auto wait = [&](int ms) {
    for (int i = 0; i < ms; i += 100) {
      air.now += 100;
      air.keep(air.bridge->tick(air.now));
    }
  };
  air.mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  auto driver = start(WakeReason::Reset);
  driver->sleep({30000, {}});
  run(*driver);
  CHECK_EQ(air.state("keys"), std::string("home"));
  for (int i = 0; i < 3; ++i) {
    wait(30000);
    driver = start(WakeReason::Timer);
    driver->sleep({30000, {}});
    run(*driver);
    CHECK(air.on(kPrefix + "state/keys") == Strings{"home"});
  }
  wait(61000);
  CHECK_EQ(air.state("keys"), std::string("not_home"));
}

TEST(driver_refuses_what_it_cannot_send) {
  Air air;
  Node node(air);
  node.pair();
  node.start();
  DeviceDriver& driver = *node.driver;
  CHECK(driver.set(node.temperature, NAN));
  CHECK(!driver.set(99, 1));
  CHECK(!driver.set(node.button, 1));
  CHECK(!driver.set(node.temperature, std::string(64, 'x')));
  CHECK(!driver.fire(node.button, "triple"));
  CHECK(!driver.fire(node.temperature, "press"));
  CHECK(!driver.call({"not an action", "", ""}));
  CHECK(!driver.watch("light/desk", {}));
  CHECK(driver.fire(node.button, "press"));

  DeviceDriver bad(node.chip, DeviceOptions{});
  bad.add(Node::entity(EntityKind::Sensor, "Bad Key"));
  CHECK(!bad.begin());
  CHECK(!bad.set(1, 1));
}

TEST(any_number_or_text_becomes_a_value) {
  CHECK(to_value(true) == Value(true));
  CHECK(to_value(5) == Value(int32_t{5}));
  CHECK(to_value(5u) == Value(int32_t{5}));
  CHECK(to_value(int64_t{1} << 40) == Value(0x1p40f));
  CHECK(to_value(21.5) == Value(21.5f));
  CHECK(to_value(NAN) == Value(Unknown{}));
  CHECK(to_value("text") == Value(std::string("text")));
  CHECK(to_value(std::string("text")) == Value(std::string("text")));
  CHECK(to_value(EnumIndex{2}) == Value(EnumIndex{2}));
  CHECK(to_value(Unknown{}) == Value(Unknown{}));
}

// Lights, covers and other entities with attributes

TEST(driver_reports_a_light_after_a_command_but_leaves_a_cover_or_a_robot_to_its_motor) {
  Air air;
  Chip chip(air);
  DeviceOptions options;
  options.name = "Node";
  options.stays_awake = true;
  DeviceDriver driver(chip, options);
  std::vector<Attributes> lit, moved;
  Entity lamp = Node::entity(EntityKind::Light, "lamp");
  lamp.attributes = {{Attr::Brightness}, {Attr::ColorTemp}, {Attr::Color}, {Attr::Transition}};
  lamp.range = Range{153, 500, 1};
  uint8_t light = 0;
  light = driver.add(lamp, [&](const Value& value) {
    lit.push_back(std::get<Attributes>(value));
    CHECK_EQ(driver.attributes(light).get(Attr::Brightness).value_or(0), 200.0f);
  });
  Entity blind = Node::entity(EntityKind::Cover, "blind");
  blind.attributes = {{Attr::Position}, {Attr::Motion}};
  const uint8_t cover = driver.add(blind, [&](const Value& value) {
    moved.push_back(std::get<Attributes>(value));
  });
  Entity robot = Node::entity(EntityKind::Vacuum, "robot");
  robot.attributes = {{Attr::Task, {"start", "dock"}}, {Attr::FanMode, {"quiet"}}};
  std::vector<Attributes> told;
  const uint8_t vacuum = driver.add(robot, [&](const Value& value) { told.push_back(std::get<Attributes>(value)); });
  auto run = [&] {
    for (int i = 0; i < 2000; ++i) {
      driver.loop();
      ++air.now;
      air.keep(air.bridge->tick(air.now));
    }
  };

  air.mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  driver.begin();
  driver.set(vacuum, Attributes{{Attr::Action, RobotState::Docked}, {Attr::FanMode, 0}});
  driver.set(light, Attributes{{Attr::On, false}, {Attr::Brightness, 200}, {Attr::Color, 0xFF0000}});
  driver.set(cover, Attributes{{Attr::Position, 100}, {Attr::Motion, Motion::Stopped}});
  run();
  CHECK_EQ(air.state("lamp"), std::string(R"({"state":"OFF","brightness":200,"color":[255,0,0]})"));
  CHECK_EQ(air.state("blind"), std::string(R"({"state":"open","position":100})"));

  air.mqtt(kPrefix + "set/lamp", "ON,color_temp=300,transition=2");
  air.mqtt(kPrefix + "set/blind", "position=20");
  air.mqtt(kPrefix + "set/robot", "START");
  run();
  CHECK(told == std::vector<Attributes>{{{Attr::Task, 0}}});
  CHECK_EQ(air.state("robot"), std::string(R"({"state":"docked","fan_speed":"quiet"})"));
  CHECK(lit == (std::vector<Attributes>{{{Attr::On, 1}, {Attr::ColorTemp, 300}, {Attr::Transition, 2}}}));
  CHECK(moved == std::vector<Attributes>{{{Attr::Position, 20}}});
  CHECK_EQ(air.state("lamp"), std::string(R"({"state":"ON","brightness":200,"color_temp":300})"));
  CHECK_EQ(air.state("blind"), std::string(R"({"state":"open","position":100})"));

  // Once an hour, in case the broker lost them
  air.published.clear();
  air.now += 60 * 60 * 1000;
  run();
  CHECK_EQ(air.state("lamp"), std::string(R"({"state":"ON","brightness":200,"color_temp":300})"));
  CHECK_EQ(air.state("blind"), std::string(R"({"state":"open","position":100})"));
  CHECK_EQ(lit.size() + moved.size() + told.size(), 3u);

  driver.set(cover, Attributes{{Attr::Motion, Motion::Closing}});
  driver.set(light, Unknown());
  CHECK(!driver.set(light, true));
  CHECK(!driver.set(light, Attributes{{Attr::Speed, 1}}));
  run();
  CHECK_EQ(air.state("blind"), std::string(R"({"state":"closing","position":100})"));
  CHECK_EQ(air.state("lamp"), std::string("{}"));
}

// Pictures

namespace {

struct Camera {
  Air air;
  Chip chip{air};
  std::optional<DeviceDriver> driver;
  uint8_t camera = 0, button = 0;
  Bytes picture;

  explicit Camera(size_t size) : picture(size) {
    for (size_t i = 0; i < size; ++i) picture[i] = static_cast<uint8_t>(i * 7 + i / 256);
    DeviceOptions options;
    options.name = "Door";
    options.stays_awake = true;
    driver.emplace(chip, options);
    camera = driver->add(Node::entity(EntityKind::Picture, "camera"));
    Entity e = Node::entity(EntityKind::Event, "button");
    e.options = {"press"};
    button = driver->add(e);
    air.mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
    driver->begin();
    run(2000);
  }

  void run(int ms) {
    for (; ms > 0; --ms) {
      driver->loop();
      ++air.now;
      air.keep(air.bridge->tick(air.now));
    }
  }

  bool send() {
    return driver->send_picture(camera, std::shared_ptr<const uint8_t>(std::shared_ptr<void>(), picture.data()),
                                picture.size());
  }

  // What the integration makes of the pieces, if none is missing.
  Bytes arrived() const {
    Bytes whole;
    for (const std::string& piece : air.on(kPrefix + "picture/camera")) {
      const Bytes bytes(piece.begin(), piece.end());
      Reader r(bytes);
      CHECK_EQ(r.u32(), crc32(picture));
      CHECK_EQ(r.u32(), picture.size());
      CHECK_EQ(r.u32(), whole.size());
      const ByteView data = r.rest();
      whole.insert(whole.end(), data.begin(), data.end());
    }
    return whole;
  }
};

}  // namespace

TEST(a_picture_arrives_piece_by_piece) {
  for (const size_t size : {size_t{1}, kPictureChunk, kPictureChunk + 1, size_t{kMaxPicture}}) {
    Camera door(size);
    CHECK(door.send());
    CHECK(!door.driver->idle());
    CHECK(!door.send());  // one after the other
    door.run(2000);
    CHECK(!door.driver->sending_picture());
    CHECK(door.arrived() == door.picture);
    CHECK_EQ(door.air.on(kPrefix + "picture/camera").size(), (size + kPictureChunk - 1) / kPictureChunk);
    CHECK(door.send());
  }
}

TEST(a_button_does_not_wait_for_a_picture) {
  Camera door(20000);
  CHECK(door.send());
  door.driver->loop();
  CHECK(door.driver->fire(door.button, "press"));
  door.run(3);
  CHECK_EQ(door.air.on(kPrefix + "event/button").size(), 1u);
  CHECK(door.driver->sending_picture());
  door.run(2000);
  CHECK(door.arrived() == door.picture);
}

TEST(a_picture_survives_lost_packets_but_not_a_lost_bridge) {
  Camera door(5000);
  CHECK(door.send());
  door.driver->loop();
  door.air.answers = false;
  door.run(150);
  door.air.answers = true;
  door.run(1000);
  CHECK(door.arrived() == door.picture);

  CHECK(door.send());
  door.air.answers = false;
  door.run(10000);
  CHECK(!door.driver->sending_picture());
}

TEST(a_picture_is_lost_when_the_broker_goes_away) {
  Camera door(5000);
  CHECK(door.send());
  door.driver->loop();
  door.air.bridge->on_mqtt_disconnected();
  door.run(3000);
  CHECK(!door.driver->sending_picture());
  CHECK(door.arrived().size() < door.picture.size());
}

TEST(only_a_camera_sends_pictures) {
  Camera door(100);
  const std::shared_ptr<const uint8_t> data(std::shared_ptr<void>(), door.picture.data());
  CHECK(!door.driver->send_picture(door.button, data, 100));
  CHECK(!door.driver->send_picture(9, data, 100));
  CHECK(!door.driver->send_picture(door.camera, data, 0));
  CHECK(!door.driver->send_picture(door.camera, data, kMaxPicture + 1));
  CHECK(!door.driver->send_picture(door.camera, nullptr, 100));
  CHECK(!door.driver->set(door.camera, 1));
}

// Makes up the life of a device: its flash, its radio and its power fail at any moment, its RTC
// memory goes bad, and the bridge is away or restarts. Once all of that works again, the device
// has to work too, without help. E2M_LIVES=20000 tries more of them, and E2M_FIRST_LIFE=123
// E2M_LIVES=1 only number 123, and says what happens in it.
namespace {

uint32_t setting(const char* name, uint32_t normal) {
  const char* value = std::getenv(name);
  return value ? static_cast<uint32_t>(std::strtoul(value, nullptr, 10)) : normal;
}

class Life {
 public:
  Life(uint32_t number, bool traced) : random_(number), traced_(traced), node_(air_) {
    node_.stays_awake = number % 3 == 0;
    node_.chip.keeps_rtc = number % 5 != 0;
    node_.chip.distorts = number % 7 == 0;
    node_.has_controls = number % 4 != 0;
    if (number % 2 == 0) node_.expire_after_s = 300;
  }

  void live() {
    air_.mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
    start(WakeReason::Reset);
    go_on(20000);
    CHECK(node_.driver->paired() || node_.chip.asleep);
    for (uint32_t steps = 20 + below(80); steps > 0; --steps) {
      if (below(3) == 0) trouble();
      if (below(3) == 0) use();
      go_on(below(4) == 0 ? below(100000) : below(500));
    }
    say("calm");
    air_.answers = node_.chip.readable = node_.chip.radio_works = true;
    node_.chip.failing_save = kNever;
    node_.chip.power_lost_at = kNever;
    // One that sleeps waits up to an hour if its flash or its radio failed again and again
    go_on(node_.stays_awake ? 3 * 60 * 1000 : 65 * 60 * 1000);
    check();
  }

 private:
  uint32_t below(uint32_t n) { return static_cast<uint32_t>(random_() % n); }

  void say(const std::string& what) {
    if (traced_) std::printf("%9llu %s\n", static_cast<unsigned long long>(air_.now), what.c_str());
  }

  void trouble() {
    switch (below(9)) {
      case 0: air_.answers = !air_.answers; return say(air_.answers ? "bridge near" : "bridge far");
      case 1: node_.chip.readable = !node_.chip.readable; return say("flash readable or not");
      case 2: node_.chip.radio_works = !node_.chip.radio_works; return say("radio works or not");
      case 3: node_.chip.failing_save = node_.chip.saves; return say("next save fails");
      case 4: node_.chip.power_lost_at = node_.chip.calls + static_cast<int>(below(12)); return say("power fails soon");
      case 5: cut_ = true; return say("reset");
      case 6: air_.start_bridge(); return say("bridge restarts");
      case 7: air_.answers = true; return say("bridge near");
      case 8: {
        auto* bytes = reinterpret_cast<uint8_t*>(&node_.chip.memory);
        bytes[below(sizeof node_.chip.memory)] ^= static_cast<uint8_t>(1u << below(8));
        return say("RTC memory changes");
      }
    }
  }

  void use() {
    if (node_.has_controls && below(2) == 0) {
      say("command");
      air_.mqtt(kPrefix + "set/relay", below(2) ? "ON" : "OFF");
    } else if (!node_.running()) {
      wakes_ = true;  // somebody opens the door
    } else {
      report();
    }
  }

  void report() {
    say("value " + std::to_string(value_ + 1));
    if (node_.driver->set(node_.temperature, ++value_)) return;
    CHECK(!node_.running());
  }

  void start(WakeReason why) {
    say(why == WakeReason::Reset ? "starts" : "wakes");
    node_.start(why);
    if (!node_.running()) return;
    report();
    if (below(4) == 0 && node_.driver->fire(node_.button, "press")) ++events_;
    if (!node_.stays_awake) node_.driver->sleep({30000 + below(60000), {}});
  }

  void go_on(uint32_t ms) {
    for (const uint64_t end = air_.now + ms; air_.now < end;) {
      if (cut_ || !node_.chip.powered || node_.chip.restarting) {
        air_.now += 200;
        cut_ = false;
        start(WakeReason::Reset);
      } else if (node_.chip.asleep) {
        // Asleep for as long as it wants, and the bridge goes on
        const uint64_t ms_left = node_.chip.asleep->ms;
        CHECK(ms_left > 0);
        const uint64_t until = air_.now + (wakes_ ? 10 : ms_left);
        while (air_.now < until) {
          air_.now = std::min(air_.now + 500, until);
          air_.keep(air_.bridge->tick(air_.now));
        }
        start(wakes_ ? WakeReason::Pin : WakeReason::Timer);
        wakes_ = false;
      } else {
        const bool busy = !node_.driver->idle() || !node_.stays_awake;
        air_.now += busy ? 1 : 5;
        air_.keep(air_.bridge->tick(air_.now));
        node_.driver->loop();
      }
    }
  }

  void check() {
    CHECK(node_.chip.flash.paired != 0);
    // Values never go back
    float last = 0;
    for (const std::string& value : air_.on(kPrefix + "state/temperature")) {
      const float now = std::strtof(value.c_str(), nullptr);
      CHECK(now >= last);
      last = now;
    }
    CHECK(static_cast<int>(last) + 2 >= value_);
    CHECK(air_.on(kPrefix + "event/button").size() <= events_);
    if (!node_.has_controls) return;
    node_.relay_commands.clear();
    say("last command");
    air_.mqtt(kPrefix + "set/relay", "ON");
    go_on(200 * 1000);
    CHECK_EQ(node_.relay_commands.size(), size_t{1});
  }

  std::mt19937 random_;
  bool traced_;
  Air air_;
  Node node_;
  int value_ = 0;
  size_t events_ = 0;
  bool cut_ = false, wakes_ = false;
};

}  // namespace

TEST(driver_works_after_random_lives) {
  const uint32_t first = setting("E2M_FIRST_LIFE", 0), lives = setting("E2M_LIVES", 40);
  for (uint32_t number = first; number < first + lives; ++number) {
    const int before = check::failures();
    Life(number, lives == 1).live();
    if (check::failures() == before) continue;
    std::printf("  random life %u\n", static_cast<unsigned>(number));
    if (check::failures() > 10) return;
  }
}
