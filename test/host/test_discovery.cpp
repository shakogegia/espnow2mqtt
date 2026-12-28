#include <algorithm>
#include <limits>

#include "check.h"
#include "espnow2mqtt/discovery.h"

using namespace e2m;

// From sanitizer/allocator_interface.h, which not every g++ package has.
extern "C" {
int __sanitizer_install_malloc_and_free_hooks(void (*on_malloc)(const volatile void*, size_t),
                                              void (*on_free)(const volatile void*));
size_t __sanitizer_get_allocated_size(const volatile void* p);
}

namespace {

size_t g_heap = 0;
size_t g_heap_peak = 0;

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
  temperature.decimals = 1;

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
  CHECK_EQ(state_topic(kDevice, "motion"), std::string("espnow2mqtt/246f28a1b2c3/state/motion"));
  CHECK_EQ(event_topic(kDevice, "button"), std::string("espnow2mqtt/246f28a1b2c3/event/button"));
  CHECK_EQ(command_topic(kDevice, "relay"), std::string("espnow2mqtt/246f28a1b2c3/set/relay"));
  CHECK_EQ(BridgeId({}).topic(kAvailabilityPart), std::string("espnow2mqtt/bridge/availability"));
}

namespace {

// What the library adds to the components of every device.
// These don't become unavailable with the device
#define kBridgeThere R"("availability":[{"topic":"espnow2mqtt/bridge/availability"}],)"
const std::string kLibraryEntities =
    R"("e2m_forget":{"platform":"button","name":"Forget device",)"
    R"("unique_id":"espnow2mqtt_246f28a1b2c3_e2m_forget",)" kBridgeThere
    R"("command_topic":"espnow2mqtt/246f28a1b2c3/set/e2m_forget","entity_category":"config"},)"
    R"("e2m_rssi":{"platform":"sensor","name":"Signal strength",)"
    R"("unique_id":"espnow2mqtt_246f28a1b2c3_e2m_rssi",)" kBridgeThere
    R"("state_topic":"espnow2mqtt/246f28a1b2c3/diagnostics",)"
    R"("value_template":"{{ value_json['rssi'] }}","unit_of_measurement":"dBm",)"
    R"("state_class":"measurement","device_class":"signal_strength",)"
    R"("entity_category":"diagnostic"},)"
    R"("e2m_loss":{"platform":"sensor","name":"Packet loss",)"
    R"("unique_id":"espnow2mqtt_246f28a1b2c3_e2m_loss",)" kBridgeThere
    R"("state_topic":"espnow2mqtt/246f28a1b2c3/diagnostics",)"
    R"("value_template":"{{ value_json['loss'] }}","unit_of_measurement":"%",)"
    R"("state_class":"measurement","entity_category":"diagnostic"},)"
    R"("e2m_route":{"platform":"sensor","name":"Connected through",)"
    R"("unique_id":"espnow2mqtt_246f28a1b2c3_e2m_route",)" kBridgeThere
    R"("state_topic":"espnow2mqtt/246f28a1b2c3/diagnostics",)"
    R"("value_template":"{{ value_json['route'] }}","entity_category":"diagnostic"},)"
    R"("e2m_last_seen":{"platform":"sensor","name":"Last seen",)"
    R"("unique_id":"espnow2mqtt_246f28a1b2c3_e2m_last_seen",)" kBridgeThere
    R"("state_topic":"espnow2mqtt/246f28a1b2c3/diagnostics",)"
    R"("value_template":"{{ now().isoformat() }}","device_class":"timestamp",)"
    R"("entity_category":"diagnostic"},)"
    R"("e2m_start":{"platform":"event","name":"Start",)"
    R"("unique_id":"espnow2mqtt_246f28a1b2c3_e2m_start",)" kBridgeThere
    R"("state_topic":"espnow2mqtt/246f28a1b2c3/diagnostics",)"
    R"("value_template":"{% if value_json.start is defined %})"
    R"({{ {'event_type': value_json.start} | tojson }}{% endif %}",)"
    R"("event_types":["power","reset","restart","crash","watchdog","brownout","other"],)"
    R"("entity_category":"diagnostic"})";

}  // namespace

TEST(discovery_payload_maps_every_kind) {
  std::string expected =
      R"({"device":{"identifiers":["espnow2mqtt_246f28a1b2c3"],"name":"Hall node","model":"HN-1",)"
      R"("sw_version":"1.2.0","via_device":"espnow2mqtt_bridge_3485180d0e0f"},)"
      R"("origin":{"name":"espnow2mqtt","sw_version":"0.46.0"},)"
      R"("availability":[{"topic":"espnow2mqtt/bridge/availability"},{"topic":)"
      R"("espnow2mqtt/246f28a1b2c3/reachable","value_template":)"
      R"("{{ 'offline' if value == 'offline' else 'online' }}"}],"availability_mode":"all",)"
      R"("components":{)"
      R"("temperature":{"platform":"sensor","name":"Temperature",)"
      R"("unique_id":"espnow2mqtt_246f28a1b2c3_temperature",)"
      R"("state_topic":"espnow2mqtt/246f28a1b2c3/state/temperature",)"
      R"("unit_of_measurement":"°C","device_class":"temperature","state_class":"measurement",)"
      R"("suggested_display_precision":1,"expire_after":900},)"
      R"("motion":{"platform":"binary_sensor","name":"Motion",)"
      R"("unique_id":"espnow2mqtt_246f28a1b2c3_motion",)"
      R"("state_topic":"espnow2mqtt/246f28a1b2c3/state/motion",)"
      R"("device_class":"motion","expire_after":900},)"
      R"("button":{"platform":"event","name":"Button",)"
      R"("unique_id":"espnow2mqtt_246f28a1b2c3_button",)"
      R"("state_topic":"espnow2mqtt/246f28a1b2c3/event/button",)"
      R"("event_types":["single","double","long"],)"
      kBridgeThere R"("device_class":"button"},)"
      R"("status":{"platform":"sensor","name":"Status",)"
      R"("unique_id":"espnow2mqtt_246f28a1b2c3_status",)"
      R"("state_topic":"espnow2mqtt/246f28a1b2c3/state/status",)"
      R"("entity_category":"diagnostic","icon":"mdi:information","expire_after":900},)"
      R"("brightness":{"platform":"number","name":"Brightness",)"
      R"("unique_id":"espnow2mqtt_246f28a1b2c3_brightness",)"
      R"("state_topic":"espnow2mqtt/246f28a1b2c3/state/brightness",)"
      R"("command_topic":"espnow2mqtt/246f28a1b2c3/set/brightness",)"
      R"("min":0,"max":100,"step":0.5,"unit_of_measurement":"%"},)"
      R"("relay":{"platform":"switch","name":"Relay",)"
      R"("unique_id":"espnow2mqtt_246f28a1b2c3_relay",)"
      R"("state_topic":"espnow2mqtt/246f28a1b2c3/state/relay",)"
      R"("command_topic":"espnow2mqtt/246f28a1b2c3/set/relay","icon":"mdi:power"},)"
      R"("mode":{"platform":"select","name":"Mode",)"
      R"("unique_id":"espnow2mqtt_246f28a1b2c3_mode",)"
      R"("state_topic":"espnow2mqtt/246f28a1b2c3/state/mode",)"
      R"("command_topic":"espnow2mqtt/246f28a1b2c3/set/mode",)"
      R"("options":["eco","comfort"],"entity_category":"config"},)"
      R"("identify":{"platform":"button","name":"Identify",)"
      R"("unique_id":"espnow2mqtt_246f28a1b2c3_identify",)"
      R"("command_topic":"espnow2mqtt/246f28a1b2c3/set/identify",)"
      R"("device_class":"identify","entity_category":"config"},)" +
      kLibraryEntities + "}}";
  CHECK_EQ(discovery_payload(kDevice, kBridge, every_kind()), expected);
}

TEST(discovery_payload_suggests_the_area_of_the_device) {
  Description d;
  d.name = "Lamp";
  d.entities.push_back(make_entity(1, EntityKind::Sensor, "it", "It"));
  const auto device = [&] {
    const std::string all = discovery_payload(kDevice, kBridge, d);
    const size_t start = all.find("\"via_device\"");
    return all.substr(start, all.find('}', start) - start);
  };
  CHECK(device().find("suggested_area") == std::string::npos);
  d.area = "Living \"room\"";
  CHECK(device().find(R"(,"suggested_area":"Living \"room\"")") != std::string::npos);
}

TEST(discovery_payload_passes_hints_on) {
  const auto with = [](EntityKind kind, uint8_t hints) {
    Description d;
    Entity e = make_entity(1, kind, "it", "It");
    e.hints = hints;
    if (kind == EntityKind::Number) e.range = Range{0, 10, 1};
    d.entities.push_back(e);
    const std::string all = discovery_payload(kDevice, kBridge, d);
    const size_t start = all.find("/set/it");
    return all.substr(start, all.find('}', start) - start);
  };
  CHECK_EQ(with(EntityKind::Text, kHintPassword | kHintDisabled),
           std::string(R"(/set/it","min":0,"max":63,"enabled_by_default":false,"mode":"password")"));
  CHECK_EQ(with(EntityKind::Number, kHintBox),
           std::string(R"(/set/it","min":0,"max":10,"step":1,"mode":"box")"));
  CHECK_EQ(with(EntityKind::Number, kHintSlider),
           std::string(R"(/set/it","min":0,"max":10,"step":1,"mode":"slider")"));
  CHECK_EQ(with(EntityKind::Switch, kHintAssumed),
           std::string(R"(/set/it","optimistic":true)"));
  // What doesn't fit, and what a later version adds
  CHECK_EQ(with(EntityKind::Switch, kHintPassword | kHintBox | 0xE0), std::string(R"(/set/it")"));
}

TEST(home_assistant_takes_a_sensor_with_the_wrong_unit) {
  Description d;
  d.entities.resize(1);
  Entity& sensor = d.entities[0];
  sensor.kind = EntityKind::Sensor;
  sensor.key = "it";
  struct {
    const char *device_class, *unit;
    bool fits;
  } const cases[] = {
      {"temperature", "°C", true},
      {"temperature", "C", false},
      {"temperature", "", false},
      {"gas", "ppb", false},  // ESPHome's sfa30 has it
      {"pm25", "\u00B5g/m³", true},  // the micro sign
      {"pm25", "\u03BCg/m³", true},  // the Greek letter
      {"reactive_power", "VAr", true},
      {"reactive_power", "va", false},
      {"aqi", "index", false},
      {"monetary", "EUR", true},
  };
  for (const auto& [device_class, unit, fits] : cases) {
    sensor.device_class = device_class;
    sensor.unit = unit;
    const std::string payload = discovery_payload(kDevice, kBridge, d);
    CHECK(payload.find("\"unit_of_measurement\":\"" + *sensor.unit) != std::string::npos);
    CHECK_EQ(payload.find("\"device_class\":\"" + *sensor.device_class) != std::string::npos, fits);
  }
  sensor.unit.reset();
  sensor.device_class = "aqi";
  CHECK(discovery_payload(kDevice, kBridge, d).find("\"device_class\":\"aqi") != std::string::npos);
}

TEST(home_assistant_takes_a_number_with_a_tiny_step) {
  Description d;
  d.entities.resize(1);
  d.entities[0].kind = EntityKind::Number;
  d.entities[0].key = "it";
  d.entities[0].range = Range{0, 2, 0.0001f};
  CHECK(discovery_payload(kDevice, kBridge, d).find("\"step\":0.001") != std::string::npos);
}

TEST(an_entity_can_have_the_name_of_its_device) {
  Description d;
  d.name = "Lamp";
  d.entities.resize(1);
  d.entities[0].kind = EntityKind::Switch;
  d.entities[0].key = "it";
  for (const char* name : {"Lamp", ""}) {
    d.entities[0].name = name;
    CHECK(discovery_payload(kDevice, kBridge, d).find("\"platform\":\"switch\",\"name\":null,") !=
          std::string::npos);
  }
  d.entities[0].name = "Lamp light";
  CHECK(discovery_payload(kDevice, kBridge, d).find("\"name\":\"Lamp light\"") != std::string::npos);
}

TEST(discovery_payload_omits_expire_after_when_zero) {
  Description d = every_kind();
  d.expire_after_s = 0;
  CHECK(discovery_payload(kDevice, kBridge, d).find("expire_after") == std::string::npos);
}

// The bridge builds this message at every connect. If it needs more RAM than
// an ESP32-C3 has left, the bridge crashes and starts again without end.
TEST(the_largest_discovery_message_is_built_in_one_buffer) {
  Description d;
  d.name = "n";
  for (uint8_t id = 0; id < kMaxStoredEntities; ++id) {
    const std::string number = std::to_string(id);
    Entity e = make_entity(id, EntityKind::Number, "k" + number, "Entity " + number);
    e.range = Range{-1.5e-30f, 1.5e30f, 0.0625f};
    d.entities.push_back(e);
  }
  Result<Bytes> encoded = encode(d);
  REQUIRE_OK(encoded);
  REQUIRE_OK(check_storable(*encoded, d));
  Description previous = d;
  for (Entity& e : previous.entities) e.key[0] = 'j';

  __sanitizer_install_malloc_and_free_hooks(
      [](const volatile void*, size_t size) {
        g_heap += size;
        g_heap_peak = std::max(g_heap_peak, g_heap);
      },
      [](const volatile void* p) {
        if (p) g_heap -= __sanitizer_get_allocated_size(p);
      });
  g_heap = g_heap_peak = 0;
  const std::vector<Message> first = device_discovery(kDevice, kBridge, d);
  const size_t alone = g_heap_peak;
  g_heap = g_heap_peak = 0;
  const std::vector<Message> changed = device_discovery(kDevice, kBridge, d, &previous);
  const size_t with_removal = g_heap_peak;

  REQUIRE(first.size() == 1 && changed.size() == 2);
  CHECK(first[0].payload.size() > 14000);
  CHECK(alone < 28000);
  CHECK(with_removal < 35000);
}

TEST(json_strings_escape_quotes_backslashes_and_control_characters) {
  Description d = every_kind();
  d.name = "q\"b\\n\nr\rt\tb\bf\fc\x01\x1f";
  std::string payload = discovery_payload(kDevice, kBridge, d);
  std::string expected = R"("name":"q\"b\\n\nr\rt\tb\bf\fc\u0001\u001f")";
  CHECK(payload.find(expected) != std::string::npos);
}

TEST(report_becomes_one_message_per_state_and_event) {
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
  const std::string base = "espnow2mqtt/246f28a1b2c3/";
  CHECK(*messages == (std::vector<Message>{
                         {base + "state/temperature", "21.5"},
                         {base + "state/motion", "ON"},
                         {base + "state/status", "None"},
                         {base + "state/brightness", "42"},
                         {base + "state/relay", "OFF"},
                         {base + "state/mode", "comfort"},
                         {base + "event/button", R"({"event_type":"double"})"},
                     }));
}

TEST(state_values_render_as_text) {
  auto text = [](uint8_t id, Value value) {
    Result<std::vector<Message>> messages =
        report_messages(kDevice, every_kind(), Report{{{id, std::move(value)}}});
    return messages && messages->size() == 1 ? messages->front().payload : "(not one message)";
  };
  CHECK_EQ(text(1, 0.1f), std::string("0.1"));
  CHECK_EQ(text(1, std::numeric_limits<float>::quiet_NaN()), std::string("None"));
  CHECK_EQ(text(1, std::numeric_limits<float>::infinity()), std::string("None"));
  CHECK_EQ(text(1, Unknown()), std::string("None"));
  CHECK_EQ(text(4, std::string("say \"hi\"")), std::string("say \"hi\""));
  CHECK_EQ(text(5, int32_t(-7)), std::string("-7"));
}

TEST(an_unknown_event_sends_nothing) {
  Result<std::vector<Message>> unknown =
      report_messages(kDevice, every_kind(), Report{{{3, Unknown()}}});
  REQUIRE_OK(unknown);
  CHECK(unknown->empty());
}

TEST(a_tag_scanner_sends_each_tag_like_an_event) {
  Description d;
  d.entities = {make_entity(1, EntityKind::Tag, "reader", "Reader")};
  const std::string topic = "espnow2mqtt/246f28a1b2c3/event/reader";
  const std::string discovery = discovery_payload(kDevice, kBridge, d);
  CHECK(discovery.find(R"("reader":{"platform":"tag","name":"Reader",)"
                       R"("unique_id":"espnow2mqtt_246f28a1b2c3_reader","topic":")" +
                       topic + R"(","value_template":"{{ value_json['tag'] }}"})") !=
        std::string::npos);

  Result<std::vector<Message>> scan =
      report_messages(kDevice, d, Report{{{1, std::string("04-A2-B3")}}});
  REQUIRE_OK(scan);
  CHECK(*scan == (std::vector<Message>{{topic, R"({"tag":"04-A2-B3"})"}}));
  CHECK(!scan->front().retain && !scan->front().is_value);
  CHECK(report_messages(kDevice, d, Report{{{1, Unknown()}}})->empty());
  CHECK_ERROR(report_messages(kDevice, d, Report{{{1, std::string()}}}), Error::BadValue);
  CHECK_ERROR(report_messages(kDevice, d, Report{{{1, 4}}}), Error::BadValue);
  CHECK(state_removals(kDevice, d).empty());
}

TEST(report_items_must_fit_the_description) {
  Description d = every_kind();
  CHECK_ERROR(report_messages(kDevice, d, Report{{{99, true}}}), Error::UnknownEntity);
  CHECK_ERROR(report_messages(kDevice, d, Report{{{7, EnumIndex{2}}}}), Error::BadValue);
  CHECK_ERROR(report_messages(kDevice, d, Report{{{3, EnumIndex{3}}}}), Error::BadValue);
  CHECK_ERROR(report_messages(kDevice, d, Report{{{3, true}}}), Error::BadValue);
  CHECK_ERROR(report_messages(kDevice, d, Report{{{1, EnumIndex{0}}}}), Error::BadValue);
}

TEST(bridge_discovery_lists_the_bridge_entities) {
  const Message message = bridge_discovery(kBridge);
  CHECK_EQ(message.topic,
           std::string("homeassistant/device/espnow2mqtt_bridge_3485180d0e0f/config"));
  CHECK_EQ(message.payload,
           std::string(
               R"({"device":{"identifiers":["espnow2mqtt_bridge_3485180d0e0f"],)"
               R"("connections":[["mac","34:85:18:0d:0e:0f"]],)"
               R"("name":"ESP-NOW Bridge","model":"espnow2mqtt","sw_version":"0.46.0"},)"
               R"("origin":{"name":"espnow2mqtt","sw_version":"0.46.0"},)"
               R"("components":{"connectivity":{"platform":"binary_sensor",)"
               R"("name":"Connection",)"
               R"("unique_id":"espnow2mqtt_bridge_3485180d0e0f_connectivity",)"
               R"("state_topic":"espnow2mqtt/bridge/availability",)"
               R"("payload_on":"online","payload_off":"offline",)"
               R"("device_class":"connectivity","entity_category":"diagnostic"},)"
               R"("permit_join":{"platform":"switch","name":"Pair new devices",)"
               R"("unique_id":"espnow2mqtt_bridge_3485180d0e0f_permit_join",)"
               R"("state_topic":"espnow2mqtt/bridge/state",)"
               R"("value_template":"{{ value_json['permit_join'] }}",)"
               R"("availability_topic":"espnow2mqtt/bridge/availability",)"
               R"("command_topic":"espnow2mqtt/bridge/set/permit_join"},)"
               R"("pairing_code":{"platform":"text","name":"Pairing code",)"
               R"("unique_id":"espnow2mqtt_bridge_3485180d0e0f_pairing_code",)"
               R"("state_topic":"espnow2mqtt/bridge/state",)"
               R"("value_template":"{{ value_json['pairing_code'] }}",)"
               R"("availability_topic":"espnow2mqtt/bridge/availability",)"
               R"("command_topic":"espnow2mqtt/bridge/set/pairing_code",)"
               R"("mode":"password","max":32,"entity_category":"config"},)"
               R"("last_pairing":{"platform":"sensor","name":"Last pairing result",)"
               R"("unique_id":"espnow2mqtt_bridge_3485180d0e0f_last_pairing",)"
               R"("state_topic":"espnow2mqtt/bridge/state",)"
               R"("value_template":"{{ value_json['last_pairing'] }}",)"
               R"("availability_topic":"espnow2mqtt/bridge/availability",)"
               R"("entity_category":"diagnostic"},)"
               R"("backup":{"platform":"sensor","name":"Backup",)"
               R"("unique_id":"espnow2mqtt_bridge_3485180d0e0f_backup",)"
               R"("state_topic":"espnow2mqtt/bridge/state",)"
               R"("value_template":"{{ value_json['backup'] }}",)"
               R"("availability_topic":"espnow2mqtt/bridge/availability",)"
               R"("entity_category":"diagnostic"},)"
               R"("led":{"platform":"switch"},"temperature":{"platform":"sensor"}}})"));
}

TEST(bridge_discovery_has_a_switch_for_an_led) {
  CHECK(bridge_discovery(kBridge, true)
            .payload.find(R"("led":{"platform":"switch","name":"LED",)"
                          R"("unique_id":"espnow2mqtt_bridge_3485180d0e0f_led",)"
                          R"("state_topic":"espnow2mqtt/bridge/state",)"
                          R"("value_template":"{{ value_json['led'] }}",)"
                          R"("availability_topic":"espnow2mqtt/bridge/availability",)"
                          R"("command_topic":"espnow2mqtt/bridge/set/led",)"
                          R"("icon":"mdi:led-outline","entity_category":"config"},)") !=
        std::string::npos);
}

TEST(bridge_discovery_has_the_chip_temperature_but_disabled) {
  CHECK(bridge_discovery(kBridge, false, true)
            .payload.find(R"("temperature":{"platform":"sensor","name":"Chip temperature",)"
                          R"("unique_id":"espnow2mqtt_bridge_3485180d0e0f_temperature",)"
                          R"("state_topic":"espnow2mqtt/bridge/health",)"
                          R"("value_template":"{{ value_json.get('temperature') }}",)"
                          R"("availability_topic":"espnow2mqtt/bridge/availability",)"
                          R"("unit_of_measurement":"°C","device_class":"temperature",)"
                          R"("state_class":"measurement","entity_category":"diagnostic",)"
                          R"("enabled_by_default":false}}})") != std::string::npos);
}

TEST(bridge_state_message_shows_that_a_code_is_set) {
  CHECK_EQ(bridge_state_message(kBridge, BridgeStatus{}).payload,
           std::string(R"({"permit_join":"OFF","pairing_code":"","last_pairing":"None since the bridge started",)"
                       R"("pairing_result":"none","pairing_device":"","pairing_error":"","backup":"Off","backup_state":"off"})"));
  Message message = bridge_state_message(kBridge, BridgeStatus{
      true, true, {"Hall \"node\"", "paired", "246f28a1b2c3", "ReservedKey"}});
  CHECK_EQ(message.topic, std::string("espnow2mqtt/bridge/state"));
  CHECK_EQ(message.payload,
           std::string(
               R"({"permit_join":"ON","pairing_code":"set","last_pairing":"Hall \"node\"",)"
                       R"("pairing_result":"paired","pairing_device":"246f28a1b2c3",)"
                       R"("pairing_error":"ReservedKey","backup":"Off","backup_state":"off"})"));
}

TEST(call_message_keeps_the_data_inside_a_json_string) {
  Message message = call_message(
      kDevice, Call{"light.turn_on", "light.desk", "{\"brightness\": 10}\n\",\"action\":\"x\x01"});
  CHECK_EQ(message.topic, std::string("espnow2mqtt/246f28a1b2c3/call"));
  CHECK_EQ(message.payload,
           std::string(R"({"action":"light.turn_on","entity_id":"light.desk",)"
                       R"("data":"{\"brightness\": 10}\n\",\"action\":\"x\u0001"})"));
}

TEST(diagnostics_message_has_signal_and_loss) {
  CHECK_EQ(diagnostics_message(kDevice, -57, 3, {}, false).payload,
           std::string(R"({"rssi":-57,"loss":3,"route":"Bridge"})"));
  CHECK_EQ(diagnostics_message(kDevice, -57, std::nullopt, {}, false).payload,
           std::string(R"({"rssi":-57,"loss":null,"route":"Bridge"})"));
  const Mac relay{0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc4};
  Message message = diagnostics_message(kDevice, -57, 3, {"The \"hall\"", relay}, true);
  CHECK_EQ(message.topic, std::string("espnow2mqtt/246f28a1b2c3/diagnostics"));
  CHECK_EQ(message.payload,
           std::string(R"({"rssi":-57,"loss":3,"route":"The \"hall\"",)"
                       R"("relay":"246f28a1b2c4","relays":1,"awake":true})"));
  CHECK_EQ(diagnostics_message(kDevice, -57, 3, {"Plug", relay, -61, Mac{1, 2, 3, 4, 5, 6}, 2}, false).payload,
           std::string(R"({"rssi":-57,"loss":3,"route":"Plug","relay":"246f28a1b2c4",)"
                       R"("relays":2,"first_relay":"010203040506","first_relay_rssi":-61})"));
  CHECK_EQ(diagnostics_message(kDevice, -57, 3, {}, false, {420, 600, Wakes{117, 57020}}).payload,
           std::string(R"({"rssi":-57,"loss":3,"route":"Bridge","awake_ms":420,"wakes_every_s":600,)"
                       R"("wakes":117,"wakes_awake_ms":57020})"));
  CHECK_EQ(diagnostics_message(kDevice, -57, 3, {}, true, {}, StartReason::Watchdog).payload,
           std::string(R"({"rssi":-57,"loss":3,"route":"Bridge","awake":true,"start":"watchdog"})"));
  // Each of them is an event type of the entity "Start"
  for (uint8_t reason = 1; reason <= 7; ++reason) {
    const std::string name = start_name(StartReason{reason});
    CHECK(discovery_payload(kDevice, kBridge, every_kind()).find("\"" + name + "\"") !=
          std::string::npos);
  }
  CHECK(start_name(StartReason::None) == nullptr);
}

TEST(command_topics_cover_the_controls_and_forget) {
  CHECK(command_topics(kDevice, every_kind()) ==
        std::vector<std::string>{"espnow2mqtt/246f28a1b2c3/set/e2m_forget",
                                 "espnow2mqtt/246f28a1b2c3/set/brightness",
                                 "espnow2mqtt/246f28a1b2c3/set/relay",
                                 "espnow2mqtt/246f28a1b2c3/set/mode",
                                 "espnow2mqtt/246f28a1b2c3/set/identify"});
}

TEST(command_topic_parses_back_to_device_and_key) {
  std::optional<CommandTarget> target =
      parse_command_topic("espnow2mqtt/246f28a1b2c3/set/relay");
  REQUIRE(target.has_value());
  CHECK(target->device == kDevice);
  CHECK(target->key == "relay");
  for (const char* topic :
       {"", "espnow2mqtt/", "espnow2mqtt/246f28a1b2c3/set/", "espnow2mqtt/246f28a1b2c3/state",
        "espnow2mqtt/246f28a1b2cg/set/relay", "espnow2mqtt/246f28a1b2c/set/relay",
        "espnow2mqtt/246f28a1b2c3/get/relay", "espnow2mqtt/bridge/set/permit_join",
        "statestream/light/desk/state"}) {
    CHECK(!parse_command_topic(topic).has_value());
  }
}

TEST(commands_parse_by_entity_kind) {
  const Description d = every_kind();
  auto parse = [&](uint8_t id, const char* payload) {
    return parse_command(*find_entity(d, id), payload);
  };
  auto gives = [&](uint8_t id, const char* payload, const Value& expected) {
    Result<Value> value = parse(id, payload);
    return value.ok() && *value == expected;
  };
  CHECK(gives(5, "42.5", 42.5f));
  CHECK(gives(5, "0", 0.0f));
  CHECK(gives(5, "1e2", 100.0f));
  CHECK(gives(6, "ON", true));
  CHECK(gives(6, "OFF", false));
  CHECK(gives(7, "comfort", EnumIndex{1}));
  CHECK(gives(8, "PRESS", true));

  for (const char* bad : {"", " 1", "1 ", "abc", "nan", "inf", "-1", "100.5", "0x10", "1e99"}) {
    CHECK_ERROR(parse(5, bad), Error::BadValue);
  }
  for (const char* bad : {"", "on", "true", "PRESS"}) CHECK_ERROR(parse(6, bad), Error::BadValue);
  CHECK_ERROR(parse(7, "boost"), Error::BadValue);
  CHECK_ERROR(parse(8, "ON"), Error::BadValue);
  for (uint8_t id : {1, 2, 3, 4}) CHECK_ERROR(parse(id, "ON"), Error::BadValue);
}
