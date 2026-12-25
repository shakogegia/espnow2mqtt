// Prints the bridge's MQTT messages for the tests in home-assistant/tests, one
// per line: a name, the topic and the payload, with tabs between them.

#include <cstdio>
#include <string>
#include <vector>

#include "espnow2mqtt/discovery.h"

using namespace e2m;

namespace {

constexpr Mac kDevice = {0xa1, 0x02, 0x03, 0x04, 0x05, 0x06};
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

void print(const char* name, const Message& m) {
  std::printf("%s\t%s\t%s\n", name, m.topic.c_str(), m.payload.c_str());
}

void print(const char* name, const std::vector<Message>& messages) {
  for (const Message& m : messages) print(name, m);
}

void print_report(const char* name, const Report& report) {
  Result<std::vector<Message>> messages = report_messages(kDevice, every_kind(), report);
  if (messages) print(name, *messages);
}

}  // namespace

int main() {
  const Description all = every_kind();
  Description changed = all;  // without temp, and door is a plain sensor now
  changed.entities.erase(changed.entities.begin());
  changed.entities[0].kind = EntityKind::Sensor;
  changed.entities[0].device_class.reset();

  print("bridge", bridge_discovery(kBridge));
  print("bridge_state", bridge_state_message(kBridge, BridgeStatus{true, true, {"Hall \"node\""}}));
  print("device", device_discovery(kDevice, kBridge, all));
  print("changed", device_discovery(kDevice, kBridge, changed, &all));
  print("removals", state_removals(kDevice, all));
  print("diagnostics", diagnostics_message(kDevice, -61, 3, "Hall \"plug\""));
  Description updating = all;
  updating.product = "test";
  updating.build = 4;
  print("updating", device_discovery(kDevice, kBridge, updating));
  const std::string now = "1.2.0 (build 4)";
  print("update_none", update_message(kDevice, UpdateStatus{now, now}));
  print("update_ready", update_message(kDevice, UpdateStatus{now, "1.2.0 (build 5)"}));
  print("update_ready", update_message(kDevice, UpdateStatus{"build 9", "build 10"}));
  print("update_runs", update_message(kDevice, UpdateStatus{now, "1.3.0 (build 5)", true, 40}));
  print("update_failed", update_message(kDevice, UpdateStatus{now, "1.3.0 (build 5)", false, {}, "No room"}));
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
