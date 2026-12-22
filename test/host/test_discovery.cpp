#include <limits>

#include "check.h"
#include "espnow2mqtt/discovery.h"

using namespace e2m;

namespace {

const Mac kDevice = {0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc3};
const Mac kBridge = {0x34, 0x85, 0x18, 0x0d, 0x0e, 0x0f};

Entity make_entity(uint8_t id, EntityKind kind, std::string key, std::string name) {
  Entity e;
  e.id = id;
  e.kind = kind;
  e.key = std::move(key);
  e.name = std::move(name);
  return e;
}

Description every_kind() {
  Description d;
  d.name = "Hall node";
  d.model = "HN-1";
  d.sw_version = "1.2.0";
  d.expire_after_s = 900;

  Entity temperature = make_entity(1, EntityKind::Sensor, "temperature", "Temperature");
  temperature.unit = "\xC2\xB0" "C";
  temperature.device_class = "temperature";
  temperature.state_class = "measurement";

  Entity motion = make_entity(2, EntityKind::BinarySensor, "motion", "Motion");
  motion.device_class = "motion";

  Entity button = make_entity(3, EntityKind::Event, "button", "Button");
  button.device_class = "button";
  button.options = {"single", "double", "long"};

  Entity status = make_entity(4, EntityKind::TextSensor, "status", "Status");
  status.entity_category = "diagnostic";
  status.icon = "mdi:information";

  Entity brightness = make_entity(5, EntityKind::Number, "brightness", "Brightness");
  brightness.unit = "%";
  brightness.range = Range{0.0f, 100.0f, 0.5f};

  Entity relay = make_entity(6, EntityKind::Switch, "relay", "Relay");
  relay.icon = "mdi:power";

  Entity mode = make_entity(7, EntityKind::Select, "mode", "Mode");
  mode.options = {"eco", "comfort"};
  mode.entity_category = "config";

  Entity identify = make_entity(8, EntityKind::Button, "identify", "Identify");
  identify.device_class = "identify";
  identify.entity_category = "config";

  d.entities = {temperature, motion, button, status, brightness, relay, mode, identify};
  return d;
}

}  // namespace

TEST(ids_and_topics_use_the_lowercase_mac) {
  CHECK_EQ(mac_text(kDevice), std::string("246f28a1b2c3"));
  CHECK_EQ(device_id(kDevice), std::string("espnow2mqtt_246f28a1b2c3"));
  CHECK_EQ(bridge_id(kBridge), std::string("espnow2mqtt_bridge_3485180d0e0f"));
  CHECK_EQ(discovery_topic(kDevice),
           std::string("homeassistant/device/espnow2mqtt_246f28a1b2c3/config"));
  CHECK_EQ(state_topic(kDevice), std::string("espnow2mqtt/246f28a1b2c3/state"));
  CHECK_EQ(event_topic(kDevice, "button"), std::string("espnow2mqtt/246f28a1b2c3/event/button"));
  CHECK_EQ(command_topic(kDevice, "relay"), std::string("espnow2mqtt/246f28a1b2c3/set/relay"));
  CHECK_EQ(std::string(kAvailabilityTopic), std::string("espnow2mqtt/bridge/availability"));
}

TEST(discovery_payload_maps_every_kind) {
  std::string expected =
      R"({"device":{"identifiers":["espnow2mqtt_246f28a1b2c3"],"name":"Hall node","model":"HN-1",)"
      R"("sw_version":"1.2.0","via_device":"espnow2mqtt_bridge_3485180d0e0f"},)"
      R"("origin":{"name":"espnow2mqtt","sw_version":"0.1.0"},)"
      R"("availability_topic":"espnow2mqtt/bridge/availability",)"
      R"("components":{)"
      R"("temperature":{"platform":"sensor","name":"Temperature",)"
      R"("unique_id":"espnow2mqtt_246f28a1b2c3_temperature",)"
      R"("state_topic":"espnow2mqtt/246f28a1b2c3/state",)"
      R"("value_template":"{{ value_json['temperature'] }}",)"
      R"("unit_of_measurement":"°C","device_class":"temperature","state_class":"measurement",)"
      R"("expire_after":900},)"
      R"("motion":{"platform":"binary_sensor","name":"Motion",)"
      R"("unique_id":"espnow2mqtt_246f28a1b2c3_motion",)"
      R"("state_topic":"espnow2mqtt/246f28a1b2c3/state",)"
      R"("value_template":"{{ value_json['motion'] }}",)"
      R"("device_class":"motion","expire_after":900},)"
      R"("button":{"platform":"event","name":"Button",)"
      R"("unique_id":"espnow2mqtt_246f28a1b2c3_button",)"
      R"("state_topic":"espnow2mqtt/246f28a1b2c3/event/button",)"
      R"("event_types":["single","double","long"],"device_class":"button"},)"
      R"("status":{"platform":"sensor","name":"Status",)"
      R"("unique_id":"espnow2mqtt_246f28a1b2c3_status",)"
      R"("state_topic":"espnow2mqtt/246f28a1b2c3/state",)"
      R"("value_template":"{{ value_json['status'] }}",)"
      R"("entity_category":"diagnostic","icon":"mdi:information","expire_after":900},)"
      R"("brightness":{"platform":"number","name":"Brightness",)"
      R"("unique_id":"espnow2mqtt_246f28a1b2c3_brightness",)"
      R"("state_topic":"espnow2mqtt/246f28a1b2c3/state",)"
      R"("value_template":"{{ value_json['brightness'] }}",)"
      R"("command_topic":"espnow2mqtt/246f28a1b2c3/set/brightness",)"
      R"("min":0,"max":100,"step":0.5,"unit_of_measurement":"%"},)"
      R"("relay":{"platform":"switch","name":"Relay",)"
      R"("unique_id":"espnow2mqtt_246f28a1b2c3_relay",)"
      R"("state_topic":"espnow2mqtt/246f28a1b2c3/state",)"
      R"("value_template":"{{ value_json['relay'] }}",)"
      R"("command_topic":"espnow2mqtt/246f28a1b2c3/set/relay","icon":"mdi:power"},)"
      R"("mode":{"platform":"select","name":"Mode",)"
      R"("unique_id":"espnow2mqtt_246f28a1b2c3_mode",)"
      R"("state_topic":"espnow2mqtt/246f28a1b2c3/state",)"
      R"("value_template":"{{ value_json['mode'] }}",)"
      R"("command_topic":"espnow2mqtt/246f28a1b2c3/set/mode",)"
      R"("options":["eco","comfort"],"entity_category":"config"},)"
      R"("identify":{"platform":"button","name":"Identify",)"
      R"("unique_id":"espnow2mqtt_246f28a1b2c3_identify",)"
      R"("command_topic":"espnow2mqtt/246f28a1b2c3/set/identify",)"
      R"("device_class":"identify","entity_category":"config"}}})";
  CHECK_EQ(discovery_payload(kDevice, kBridge, every_kind()), expected);
}

TEST(discovery_payload_omits_expire_after_when_zero) {
  Description d = every_kind();
  d.expire_after_s = 0;
  CHECK(discovery_payload(kDevice, kBridge, d).find("expire_after") == std::string::npos);
}

TEST(json_strings_escape_quotes_backslashes_and_control_characters) {
  Description d = every_kind();
  d.name = "q\"b\\n\nr\rt\tb\bf\fc\x01\x1f";
  std::string payload = discovery_payload(kDevice, kBridge, d);
  std::string expected = R"("name":"q\"b\\n\nr\rt\tb\bf\fc\u0001\u001f")";
  CHECK(payload.find(expected) != std::string::npos);
}

TEST(report_becomes_one_state_message_and_one_message_per_event) {
  Report report{{
      {1, 21.5f},
      {2, true},
      {3, EnumIndex{1}},
      {4, Unknown()},
      {5, int32_t(42)},
      {6, false},
      {7, EnumIndex{1}},
      {8, true},
  }};
  Result<std::vector<Message>> messages = report_messages(kDevice, every_kind(), report);
  REQUIRE_OK(messages);
  REQUIRE(messages->size() == 2);
  CHECK_EQ((*messages)[0].topic, std::string("espnow2mqtt/246f28a1b2c3/state"));
  CHECK_EQ((*messages)[0].payload,
           std::string(
               R"({"temperature":21.5,"motion":"ON","brightness":42,"relay":"OFF","mode":"comfort"})"));
  CHECK_EQ((*messages)[1].topic, std::string("espnow2mqtt/246f28a1b2c3/event/button"));
  CHECK_EQ((*messages)[1].payload, std::string(R"({"event_type":"double"})"));
}

TEST(state_values_render_as_json) {
  Report report{{{1, 0.1f}, {4, std::string("say \"hi\"")}, {5, int32_t(-7)}}};
  Result<std::vector<Message>> messages = report_messages(kDevice, every_kind(), report);
  REQUIRE_OK(messages);
  REQUIRE(messages->size() == 1);
  CHECK_EQ((*messages)[0].payload,
           std::string(R"({"temperature":0.1,"status":"say \"hi\"","brightness":-7})"));

  Report not_finite{{{1, std::numeric_limits<float>::quiet_NaN()}}};
  Result<std::vector<Message>> nan_messages = report_messages(kDevice, every_kind(), not_finite);
  REQUIRE_OK(nan_messages);
  REQUIRE(nan_messages->size() == 1);
  CHECK_EQ((*nan_messages)[0].payload, std::string(R"({"temperature":null})"));
}

TEST(report_with_only_events_or_unknowns_sends_no_state_message) {
  Result<std::vector<Message>> events =
      report_messages(kDevice, every_kind(), Report{{{3, EnumIndex{2}}}});
  REQUIRE_OK(events);
  REQUIRE(events->size() == 1);
  CHECK_EQ((*events)[0].payload, std::string(R"({"event_type":"long"})"));

  Result<std::vector<Message>> unknowns =
      report_messages(kDevice, every_kind(), Report{{{1, Unknown()}, {3, Unknown()}}});
  REQUIRE_OK(unknowns);
  CHECK(unknowns->empty());
}

TEST(report_items_must_fit_the_description) {
  Description d = every_kind();
  CHECK_ERROR(report_messages(kDevice, d, Report{{{99, true}}}), Error::UnknownEntity);
  CHECK_ERROR(report_messages(kDevice, d, Report{{{7, EnumIndex{2}}}}), Error::BadValue);
  CHECK_ERROR(report_messages(kDevice, d, Report{{{3, EnumIndex{3}}}}), Error::BadValue);
  CHECK_ERROR(report_messages(kDevice, d, Report{{{3, true}}}), Error::BadValue);
  CHECK_ERROR(report_messages(kDevice, d, Report{{{1, EnumIndex{0}}}}), Error::BadValue);
}
