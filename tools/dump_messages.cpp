// Prints the bridge's MQTT messages for the tests in home-assistant/tests, one
// per line: a name, the topic and the payload, with tabs between them.
//
//   dump_messages <key> <command>
//
// prints the state of that entity of the device "types" after the command, as if the
// device had carried it out, or nothing if the bridge refuses the command.
//
//   dump_messages linkable
//   dump_messages links <text>
//
// print which of those entities a link may control, and the list of links as the bridge reads it.

#include <cstdio>
#include <string>
#include <vector>

#include "espnow2mqtt/attributes.h"
#include "espnow2mqtt/discovery.h"
#include "espnow2mqtt/infrared.h"
#include "espnow2mqtt/links.h"
#include "espnow2mqtt/radio.h"

using namespace e2m;

namespace {

constexpr Mac kDevice = {0xa1, 0x02, 0x03, 0x04, 0x05, 0x06};
constexpr Mac kRelay = {0xa1, 0x02, 0x03, 0x04, 0x05, 0x07};
constexpr Mac kBridge = {0xb1, 0x02, 0x03, 0x04, 0x05, 0x06};

Entity entity(uint8_t id, EntityKind kind, const char* key) {
  Entity e;
  e.id = id;
  e.kind = kind;
  e.key = key;
  e.name = key;
  return e;
}

Description every_kind() {
  Description d;
  d.name = "Test";
  d.model = "ESP32-C3";
  d.sw_version = "1";
  d.expire_after_s = 60;
  d.entities = {entity(1, EntityKind::Sensor, "temp"),   entity(2, EntityKind::BinarySensor, "door"),
                entity(3, EntityKind::Event, "button"),  entity(4, EntityKind::TextSensor, "status"),
                entity(5, EntityKind::Number, "level"),  entity(6, EntityKind::Switch, "relay"),
                entity(7, EntityKind::Select, "mode"),   entity(8, EntityKind::Button, "restart")};
  d.entities[0].unit = "°C";
  d.entities[0].device_class = "temperature";
  d.entities[0].state_class = "measurement";
  d.entities[1].device_class = "door";
  d.entities[2].options = {"press", "hold"};
  d.entities[4].range = Range{0, 100, 1};
  d.entities[6].options = {"eco", "comfort"};
  return d;
}

constexpr Mac kTypes = {0xa2, 0x02, 0x03, 0x04, 0x05, 0x06};
constexpr Mac kHints = {0xa3, 0x02, 0x03, 0x04, 0x05, 0x06};
constexpr Mac kPlaced = {0xa4, 0x02, 0x03, 0x04, 0x05, 0x06};

// Every kind with attributes, once with all of them and once with as few as possible.
Description types() {
  Description d;
  d.name = "Types";
  d.model = "ESP32-C3";
  d.sw_version = "1";
  d.expire_after_s = 60;
  auto add = [&](EntityKind kind, const char* key, std::vector<AttrSpec> attributes = {},
                 std::optional<Range> range = std::nullopt) {
    Entity e = entity(static_cast<uint8_t>(d.entities.size() + 1), kind, key);
    e.attributes = std::move(attributes);
    e.range = range;
    d.entities.push_back(std::move(e));
  };
  add(EntityKind::Light, "lamp",
      {{Attr::Brightness}, {Attr::ColorTemp}, {Attr::Color}, {Attr::Transition},
       {Attr::Effect, {"None", "Rainbow, slow"}}},
      Range{153, 500, 1});
  add(EntityKind::Light, "bulb");
  add(EntityKind::Cover, "blind", {{Attr::Position}, {Attr::Tilt}, {Attr::Motion}});
  add(EntityKind::Cover, "gate");
  add(EntityKind::Valve, "tap", {{Attr::Position}, {Attr::Motion}});
  add(EntityKind::Valve, "hose");
  add(EntityKind::Lock, "door", {{Attr::Latch}});
  add(EntityKind::Lock, "bolt");
  add(EntityKind::Fan, "fan",
      {{Attr::Speed}, {Attr::Oscillating}, {Attr::Direction}, {Attr::Preset, {"auto"}}},
      Range{1, 4, 1});
  add(EntityKind::Fan, "hood");
  add(EntityKind::Climate, "heating",
      {{Attr::Mode, {"off", "heat"}}, {Attr::Action}, {Attr::CurrentTemperature},
       {Attr::CurrentHumidity}, {Attr::TargetTemperature}, {Attr::Preset, {"eco"}},
       {Attr::TargetHumidity}},
      Range{5, 30, 0.5f});
  add(EntityKind::Climate, "ac",
      {{Attr::Mode, {"off", "cool", "heat_cool"}}, {Attr::TargetTemperature}, {Attr::TargetLow}, {Attr::TargetHigh},
       {Attr::FanMode, {"auto", "low"}}, {Attr::SwingMode, {"off", "both"}}},
      Range{16, 30, 1});
  add(EntityKind::Text, "note");
  add(EntityKind::Tag, "reader");
  add(EntityKind::Siren, "siren", {{Attr::Tone, {"Fire", "Doorbell, short"}}, {Attr::Volume}, {Attr::Duration}});
  add(EntityKind::Siren, "buzzer");
  add(EntityKind::Humidifier, "mist",
      {{Attr::TargetHumidity}, {Attr::CurrentHumidity}, {Attr::Mode, {"Normal", "Quiet, slow"}}, {Attr::Action}},
      Range{35, 75, 1});
  add(EntityKind::Humidifier, "dryer", {{Attr::TargetHumidity}}, Range{30, 100, 1});
  d.entities.back().device_class = "dehumidifier";
  add(EntityKind::Date, "changed");
  add(EntityKind::Time, "alarm");
  add(EntityKind::DateTime, "next");
  add(EntityKind::WaterHeater, "boiler",
      {{Attr::On}, {Attr::Mode, {"off", "eco", "gas"}}, {Attr::CurrentTemperature}, {Attr::TargetTemperature}},
      Range{35, 65, 1});
  add(EntityKind::WaterHeater, "kettle", {{Attr::Mode, {"on"}}, {Attr::CurrentTemperature}});
  add(EntityKind::InfraredEmitter, "led");
  add(EntityKind::InfraredReceiver, "eye");
  add(EntityKind::AlarmPanel, "house");
  d.entities.back().options = {"arm_home", "arm_away", "trigger", "code", "code_to_arm"};
  add(EntityKind::AlarmPanel, "shed");
  d.entities.back().options = {"arm_away"};
  add(EntityKind::Notify, "display");
  add(EntityKind::Presence, "keys", {}, Range{0, 600, 0});
  add(EntityKind::Vacuum, "robot",
      {{Attr::Task, {"start", "pause", "stop", "dock", "clean_spot", "locate"}}, {Attr::FanMode, {"quiet", "Turbo, loud"}}});
  add(EntityKind::Vacuum, "sweeper", {{Attr::Task, {"start"}}});
  add(EntityKind::LawnMower, "mower", {{Attr::Task, {"start", "pause", "stop", "dock"}}});
  add(EntityKind::LawnMower, "goat", {{Attr::Task, {"start"}}});
  add(EntityKind::Picture, "camera");
  // As ESPHome's sfa30 describes it. Home Assistant has other units for a gas
  add(EntityKind::Sensor, "formaldehyde");
  d.entities.back().device_class = "gas";
  d.entities.back().unit = "ppb";
  add(EntityKind::Number, "factor", {}, Range{0, 2, 0.0001f});
  add(EntityKind::Button, "main");
  d.entities.back().name = d.name;  // name: None in ESPHome
  // Home Assistant gets nothing for it
  add(EntityKind::Action, "show");
  d.entities.back().options = {"line:string", "seconds:int"};
  // Home Assistant has them from the integration
  add(EntityKind::RadioTransmitter, "sender", {}, Range{433920, 433920, 0});
  add(EntityKind::RadioReceiver, "ear");
  return d;
}

Report types_state() {
  return Report{{
      {1, Attributes{{Attr::On, 1}, {Attr::Brightness, 128}, {Attr::Color, 0xFF0000}, {Attr::Effect, 0}}},
      {2, Attributes{{Attr::On, 0}}},
      {3, Attributes{{Attr::Position, 40}, {Attr::Tilt, 100}, {Attr::Motion, Motion::Closing}}},
      {4, Attributes{{Attr::Position, 0}, {Attr::Motion, 0}}},
      {5, Attributes{{Attr::Position, 25}, {Attr::Motion, 0}}},
      {6, Attributes{{Attr::Position, 100}}},
      {7, Attributes{{Attr::Lock, LockState::Locked}}},
      {8, Attributes{{Attr::Lock, LockState::Jammed}}},
      {9, Attributes{{Attr::On, 1}, {Attr::Speed, 2}, {Attr::Oscillating, 1}, {Attr::Direction, 1}}},
      {10, Attributes{{Attr::On, 0}}},
      {11, Attributes{{Attr::Mode, 1}, {Attr::Action, ClimateAction::Heating}, {Attr::CurrentTemperature, 19.4f},
                      {Attr::CurrentHumidity, 45}, {Attr::TargetTemperature, 21.5f}, {Attr::Preset, 0},
                      {Attr::TargetHumidity, 55}}},
      {12, Attributes{{Attr::Mode, 2}, {Attr::TargetLow, 20}, {Attr::TargetHigh, 25}, {Attr::FanMode, 1},
                      {Attr::SwingMode, 0}}},
      {13, std::string("hello")},
      {15, Attributes{{Attr::On, 1}, {Attr::Tone, 1}, {Attr::Volume, 40}}},
      {16, Attributes{{Attr::On, 0}}},
      {17, Attributes{{Attr::On, 1}, {Attr::TargetHumidity, 50}, {Attr::CurrentHumidity, 43.5f}, {Attr::Mode, 1},
                      {Attr::Action, HumidifierAction::Humidifying}}},
      {18, Attributes{{Attr::On, 0}, {Attr::TargetHumidity, 60}}},
      {19, std::string("2026-12-25")},
      {20, std::string("07:30:00")},
      {21, std::string("2026-12-25T07:30:00Z")},
      {22, Attributes{{Attr::Mode, 1}, {Attr::CurrentTemperature, 48.5f}, {Attr::TargetTemperature, 55}}},
      {23, Attributes{{Attr::Mode, 0}, {Attr::CurrentTemperature, 95}}},
      {26, EnumIndex{0}},
      {27, EnumIndex{2}},
      {30, Attributes{{Attr::Action, RobotState::Docked}, {Attr::FanMode, 0}}},
      {31, Attributes{{Attr::Action, RobotState::Error}}},
      {32, Attributes{{Attr::Action, RobotState::Working}}},
      {33, Attributes{{Attr::Action, RobotState::Returning}}},
      {35, 12.0f},
      {36, 1.5f},
  }};
}

void print(const char* name, const Message& m) {
  std::printf("%s\t%s\t%s\n", name, m.topic.c_str(), m.payload.c_str());
}

void print(const char* name, const std::vector<Message>& messages) {
  for (const Message& m : messages) print(name, m);
}

void print(const char* name, const Mac& device, Reachable reachable) {
  print(name, {reachable_topic(device), reachable_text(reachable)});
}

void print_report(const char* name, const Report& report) {
  Result<std::vector<Message>> messages = report_messages(kDevice, every_kind(), report);
  if (messages) print(name, *messages);
}

void print_types(const char* name, const Report& report) {
  Result<std::vector<Message>> messages = report_messages(kTypes, types(), report);
  if (messages) print(name, *messages);
}

int obey(const std::string& key, const std::string& command) {
  const Description d = types();
  for (const Entity& e : d.entities) {
    if (e.key != key) continue;
    Result<Value> value = parse_command(e, command);
    if (!value) return 1;
    if (const Attributes* newer = std::get_if<Attributes>(&*value)) {
      Attributes all;
      for (const ReportItem& item : types_state().items) {
        if (item.entity_id == e.id) all = std::get<Attributes>(item.value);
      }
      if (newer->get(Attr::Latch)) all.set(Attr::Lock, LockState::Open);
      if (moves(e.kind)) all.remove(Attr::Motion);
      if (e.kind == EntityKind::WaterHeater && newer->has(Attr::On)) all.set(Attr::Mode, *newer->get(Attr::On));
      update_state(all, *newer);
      all.remove(Attr::Duration);
      if (newer->has(Attr::Task)) {
        const std::string& task = find_spec(e, Attr::Task)->options[static_cast<size_t>(*newer->get(Attr::Task))];
        if (task == "start" || task == "clean_spot") all.set(Attr::Action, RobotState::Working);
        if (task == "pause") all.set(Attr::Action, RobotState::Paused);
        if (task == "stop") all.set(Attr::Action, RobotState::Idle);
        if (task == "dock") all.set(Attr::Action, RobotState::Returning);
        all.remove(Attr::Task);
      }
      value = Value(all);
    }
    print_types("obeyed", Report{{{e.id, *value}}});
    return 0;
  }
  return 1;
}

}  // namespace

// Which of the types a link may control
int linkable() {
  for (const Entity& e : types().entities) {
    if (can_be_linked(e)) std::printf("%s\n", e.key.c_str());
  }
  return 0;
}

int read_links(const char* text) {
  const Result<std::vector<ControlLink>> links = parse_links(text);
  if (links) std::printf("%s", links_text(*links).c_str());
  return links ? 0 : 1;
}

int main(int argc, char** argv) {
  if (argc == 2 && std::string(argv[1]) == "linkable") return linkable();
  if (argc == 3 && std::string(argv[1]) == "links") return read_links(argv[2]);
  if (argc == 3) return obey(argv[1], argv[2]);

  const Description all = every_kind();
  Description changed = all;  // since instead of temp, and door is a plain sensor now
  changed.entities[0] = entity(9, EntityKind::Date, "since");
  changed.entities[1].kind = EntityKind::Sensor;
  changed.entities[1].device_class.reset();

  print("bridge", bridge_discovery(kBridge));
  print("bridge_led", bridge_discovery(kBridge, true));
  print("bridge_temperature", bridge_discovery(kBridge, false, true));
  print("bridge_health", health_message(kBridge, {90, 7, -61, 6, 120000, 3, 42}));
  print("bridge_health_cold", health_message(kBridge, {90, 7, -61, 6, 120000, 3}));
  print("bridge_led_on", bridge_state_message(kBridge, BridgeStatus{false, false, {}, "Off", "off", BridgeLed{true}}));
  print("bridge_state", bridge_state_message(kBridge, BridgeStatus{true, true, {"Hall \"node\""}}));
  print("awake", kDevice, Reachable::Awake);
  print("gone", kDevice, Reachable::Gone);
  // The broker retains the second one. The tests have no broker, so it comes last.
  print("device", device_discovery(kDevice, kBridge, all));
  print("device", kDevice, Reachable::Unknown);
  print("changed", device_discovery(kDevice, kBridge, changed, &all));
  print("removals", state_removals(kDevice, all));
  print("diagnostics", diagnostics_message(kDevice, -61, 3, {"Hall \"plug\"", kRelay}, true));
  print("diagnostics_early", diagnostics_message(kDevice, -61, std::nullopt, {}, true));
  print("diagnostics_start",
        diagnostics_message(kDevice, -61, 3, {}, true, {}, StartReason::Crash));
  print("types", device_discovery(kTypes, kBridge, types()));
  print("types_reachable", kTypes, Reachable::Unknown);
  print_types("types_state", types_state());
  Report unknown;
  for (const Entity& e : types().entities) {
    const bool has_unknown = e.kind != EntityKind::Text && e.kind != EntityKind::Presence && e.kind != EntityKind::Picture;
    if (has_unknown && !comes_in_parts(e.kind)) unknown.items.push_back({e.id, Unknown()});
  }
  print_types("types_unknown", unknown);
  print_types("types_scan", Report{{{14, std::string("04-A2-\"B3\"")}}});
  print_types("types_signal", Report{{{25, Part{0, 1, *encode(Signal{0, {9000, -4500, 560}})}}}});
  print_types("types_radio_signal",
              Report{{{40, Part{0, 1, *encode(RadioSignal{433920000, Modulation::OnOff, 1, {350, -1050, 350}})}}}});
  Description hints;
  hints.name = "Hints";
  const auto hint = [&](EntityKind kind, const char* key, uint8_t value) {
    Entity e = entity(static_cast<uint8_t>(hints.entities.size() + 1), kind, key);
    e.hints = value;
    if (kind == EntityKind::Number) e.range = Range{0, 10, 1};
    hints.entities.push_back(std::move(e));
  };
  hint(EntityKind::Text, "secret", kHintPassword);
  hint(EntityKind::Sensor, "rare", kHintDisabled);
  hint(EntityKind::Number, "box", kHintBox);
  hint(EntityKind::Number, "slider", kHintSlider);
  hint(EntityKind::Switch, "blind", kHintAssumed);
  hint(EntityKind::Light, "lamp", kHintFlash);
  print("hints", device_discovery(kHints, kBridge, hints));
  print("hints", kHints, Reachable::Unknown);
  // A device that says where it is
  Description placed;
  placed.name = "Meter";
  placed.area = "Kitchen";
  placed.entities.push_back(entity(1, EntityKind::Sensor, "power"));
  print("placed", device_discovery(kPlaced, kBridge, placed));
  Description updating = all;
  updating.product = "test";
  updating.build = 4;
  print("updating", device_discovery(kDevice, kBridge, updating));
  print("updating", kDevice, Reachable::Unknown);
  const std::string now = "1.2.0 (build 4)";
  print("update_none", update_message(kDevice, UpdateStatus{"garden_sensor", now, now}));
  print("update_ready", update_message(kDevice, UpdateStatus{"garden_sensor", now, "1.2.0 (build 5)"}));
  print("update_ready", update_message(kDevice, UpdateStatus{"garden_sensor", "build 9", "build 10"}));
  // Numbered by their time, as ESPHome does: 19:24:42, 19:27:41 and 19:27:59 UTC
  print("update_dated", update_message(kDevice, UpdateStatus{"garden_sensor", "build 1798485882", "1.3.0 (build 1798486061)"}));
  print("update_same_minute", update_message(kDevice, UpdateStatus{"garden_sensor", "build 1798486061", "build 1798486079"}));
  print("update_same", update_message(kDevice, UpdateStatus{"garden_sensor", "build 1798486061", "build 1798486061"}));
  print("update_numbered", update_message(kDevice, UpdateStatus{"garden_sensor", "build 5", "build 4000000001"}));
  print("update_waits", update_message(kDevice, UpdateStatus{"garden_sensor", now, "1.3.0 (build 5)", true}));
  print("update_runs", update_message(kDevice, UpdateStatus{"garden_sensor", now, "1.3.0 (build 5)", true, 40}));
  print("update_failed", update_message(kDevice, UpdateStatus{"garden_sensor", now, "1.3.0 (build 5)", false, {}, "No room"}));
  UpdateStatus risky{"garden_sensor", now, "1.3.0 (build 5)", false, {}, "No room"};
  risky.risky = true;
  print("update_risky", update_message(kDevice, risky));
  print_report("full", Report{{{1, 21.5f},
                               {2, true},
                               {3, EnumIndex{1}},
                               {4, std::string("say \"hi\"")},
                               {5, int32_t(5)},
                               {6, true},
                               {7, EnumIndex{0}}}});
  print_report("partial", Report{{{1, 22.5f}}});
  print_report("unknown", Report{{{1, Unknown()},
                                  {2, Unknown()},
                                  {4, Unknown()},
                                  {5, Unknown()},
                                  {6, Unknown()},
                                  {7, Unknown()}}});
}
