#include <algorithm>
#include <set>

#include "check.h"
#include "espnow2mqtt/bridge.h"

using namespace e2m;

namespace {

const Mac kBridge = {0x34, 0x85, 0x18, 0x0d, 0x0e, 0x0f};
constexpr uint32_t kBridgeEpoch = 5;

Entity make_entity(uint8_t id, EntityKind kind, std::string key, std::string name) {
  Entity e;
  e.id = id;
  e.kind = kind;
  e.key = std::move(key);
  e.name = std::move(name);
  return e;
}

Description hall_node() {
  Description d;
  d.name = "Hall node";
  d.model = "HN-1";
  d.sw_version = "1.2.0";
  Entity button = make_entity(2, EntityKind::Event, "button", "Button");
  button.options = {"single", "double"};
  d.entities = {make_entity(1, EntityKind::Sensor, "temperature", "Temperature"), button};
  return d;
}

const std::string kLibraryEntities =
    R"("e2m_forget":{"platform":"button","name":"Forget",)"
    R"("unique_id":"espnow2mqtt_246f28a1b2c3_e2m_forget",)"
    R"("command_topic":"espnow2mqtt/246f28a1b2c3/set/e2m_forget","entity_category":"config"},)"
    R"("e2m_rssi":{"platform":"sensor","name":"Signal strength",)"
    R"("unique_id":"espnow2mqtt_246f28a1b2c3_e2m_rssi",)"
    R"("state_topic":"espnow2mqtt/246f28a1b2c3/diagnostics",)"
    R"("value_template":"{{ value_json['rssi'] }}","unit_of_measurement":"dBm",)"
    R"("state_class":"measurement","device_class":"signal_strength",)"
    R"("entity_category":"diagnostic"},)"
    R"("e2m_loss":{"platform":"sensor","name":"Packet loss",)"
    R"("unique_id":"espnow2mqtt_246f28a1b2c3_e2m_loss",)"
    R"("state_topic":"espnow2mqtt/246f28a1b2c3/diagnostics",)"
    R"("value_template":"{{ value_json['loss'] }}","unit_of_measurement":"%",)"
    R"("state_class":"measurement","entity_category":"diagnostic"},)"
    R"("e2m_last_seen":{"platform":"sensor","name":"Last seen",)"
    R"("unique_id":"espnow2mqtt_246f28a1b2c3_e2m_last_seen",)"
    R"("state_topic":"espnow2mqtt/246f28a1b2c3/diagnostics",)"
    R"("value_template":"{{ now().isoformat() }}","device_class":"timestamp",)"
    R"("entity_category":"diagnostic"})";

// The payload Home Assistant gets for a device named like hall_node().
std::string hall_payload(const std::string& components) {
  return R"({"device":{"identifiers":["espnow2mqtt_246f28a1b2c3"],"name":"Hall node",)"
         R"("model":"HN-1","sw_version":"1.2.0",)"
         R"("via_device":"espnow2mqtt_bridge_3485180d0e0f"},)"
         R"("origin":{"name":"espnow2mqtt","sw_version":"0.1.0"},)"
         R"("availability_topic":"espnow2mqtt/bridge/availability",)"
         R"("components":{)" +
         components + "," + kLibraryEntities + "}}";
}

const std::string kHallTopic = "homeassistant/device/espnow2mqtt_246f28a1b2c3/config";
const std::string kTemperature =
    R"("temperature":{"platform":"sensor","name":"Temperature",)"
    R"("unique_id":"espnow2mqtt_246f28a1b2c3_temperature",)"
    R"("state_topic":"espnow2mqtt/246f28a1b2c3/state",)"
    R"("value_template":"{{ value_json['temperature'] }}"})";
const std::string kButton =
    R"("button":{"platform":"event","name":"Button",)"
    R"("unique_id":"espnow2mqtt_246f28a1b2c3_button",)"
    R"("state_topic":"espnow2mqtt/246f28a1b2c3/event/button",)"
    R"("event_types":["single","double"]})";

// A clock reading long after the bridge booted.
constexpr uint64_t kNow = 1000000;
constexpr RadioInfo kClose = {{0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc3}, -50};

// Seals frames the way a device does.
struct Device {
  Mac mac;
  Key key;
  uint32_t epoch = 1;
  uint32_t counter = 0;
  uint32_t peer_epoch = kBridgeEpoch;
  Bytes description = {};

  uint16_t hash() const { return description_hash(description); }

  Bytes frame(PacketType type, ByteView payload) {
    Result<Bytes> sealed =
        seal(key, Header{type, mac, Seq{epoch, counter++}, peer_epoch, hash(), 2}, payload);
    return sealed ? *sealed : Bytes();
  }

  template <class Payload>
  Bytes frame(PacketType type, const Payload& payload) {
    Result<Bytes> encoded = encode(payload);
    return encoded ? frame(type, ByteView(*encoded)) : Bytes();
  }

  Bytes report(const Report& report) { return frame(PacketType::Report, report); }
  Bytes hello(const Hello& hello = {}) { return frame(PacketType::Hello, hello); }

  std::vector<Bytes> describe() {
    std::vector<Bytes> frames;
    Result<std::vector<Bytes>> parts = split_description(description);
    if (!parts) return frames;
    for (const Bytes& part : *parts) frames.push_back(frame(PacketType::Describe, ByteView(part)));
    return frames;
  }

  void set(const Description& d) {
    Result<Bytes> encoded = encode(d);
    description = encoded ? *encoded : Bytes();
  }
};

Device hall_device() {
  Device d{{0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc3}, {{1, 2, 3, 4, 5, 6, 7, 8, 9}}};
  d.set(hall_node());
  return d;
}

Device other_device() {
  Device d{{0x24, 0x6f, 0x28, 0xff, 0xff, 0xff}, {{9, 8, 7}}};
  d.set(hall_node());
  return d;
}

// Runs tick() until every device is announced.
Effects connect(Bridge& bridge) {
  Effects all = bridge.on_mqtt_connected();
  for (size_t i = 0; i < kMaxDevices; ++i) {
    Effects more = bridge.tick(kNow);
    all.publish.insert(all.publish.end(), more.publish.begin(), more.publish.end());
    all.subscribe.insert(all.subscribe.end(), more.subscribe.begin(), more.subscribe.end());
  }
  return all;
}

Bridge bridge_with(const std::vector<Device>& devices, uint32_t epoch = kBridgeEpoch) {
  Bridge bridge(kBridge, epoch, 0);
  for (const Device& device : devices) bridge.restore({device.mac, {device.key, {}}});
  connect(bridge);
  return bridge;
}

Effects receive(Bridge& bridge, const Bytes& frame, uint64_t now = kNow) {
  return bridge.receive(frame, kClose, now);
}

// Sends every part of the description. Returns the effects of the last one.
Effects describe(Bridge& bridge, Device& device, uint64_t now = kNow) {
  Effects last;
  for (const Bytes& frame : device.describe()) last = receive(bridge, frame, now);
  return last;
}

// A bridge that knows the device's description and just published its
// diagnostics, so that they don't show up in the next messages.
Bridge ready_bridge(Device& device) {
  Bridge bridge = bridge_with({device});
  describe(bridge, device);
  receive(bridge, device.report(Report{}));
  return bridge;
}

struct Answer {
  Header header;
  Bytes payload;

  Ack ack() const {
    Reader r(payload);
    Result<Ack> ack = decode_ack(ByteView(payload).first(5));
    return ack ? *ack : Ack{};
  }
};

// Opens the only frame that the bridge sent, the way the device does.
Result<Answer> opened(const Device& device, const Effects& effects) {
  if (effects.refused && *effects.refused != Error::OtherEpoch) return *effects.refused;
  if (effects.send.size() != 1) return Error::Truncated;
  Result<Packet> packet = open(device.key, effects.send[0].bytes);
  if (!packet) return packet.error();
  return Answer{packet->header, packet->payload};
}

std::vector<std::string> topics(const Effects& effects) {
  std::vector<std::string> out;
  for (const Publish& p : effects.publish) out.push_back(p.topic);
  return out;
}

std::string payload_on(const Effects& effects, const std::string& topic) {
  std::string found = "(nothing)";
  for (const Publish& p : effects.publish) {
    if (p.topic == topic) found = p.payload;
  }
  return found;
}

const std::string kState = "espnow2mqtt/246f28a1b2c3/state";
const std::string kEvent = "espnow2mqtt/246f28a1b2c3/event/button";
const std::string kDiagnostics = "espnow2mqtt/246f28a1b2c3/diagnostics";

// A valid description that is exactly `size` bytes long when encoded.
Description description_of_size(size_t size) {
  constexpr size_t kEmpty = 6;
  constexpr size_t kLargestEntity = 71;
  Description d;
  size_t left = size - kEmpty;
  while (left >= 2 * kLargestEntity) {
    size_t i = d.entities.size();
    std::string key = "k" + std::string(i < 10 ? "0" : "") + std::to_string(i);
    d.entities.push_back(make_entity(static_cast<uint8_t>(i), EntityKind::Sensor, key,
                                     std::string(63, 'n')));
    left -= kLargestEntity;
  }
  for (std::string* field : {&d.name, &d.model, &d.sw_version}) {
    size_t n = std::min<size_t>(left, 63);
    *field = std::string(n, 'd');
    left -= n;
  }
  return d;
}

}  // namespace

// Descriptions and reports

TEST(bridge_asks_for_a_description_when_it_has_none) {
  Device device = hall_device();
  Bridge bridge = bridge_with({device});

  Effects effects = receive(bridge, device.report(Report{{{1, 21.5f}}}));
  CHECK(effects.publish.empty());
  CHECK(effects.save.empty());
  Result<Answer> answer = opened(device, effects);
  REQUIRE_OK(answer);
  CHECK(answer->ack().describe_again);
  CHECK(!answer->ack().resync);
  CHECK_EQ(answer->header.desc_hash, 0);
}

TEST(bridge_ack_names_the_packet_the_epochs_and_the_stored_description) {
  Device device = hall_device();
  device.counter = 0x01020304;
  device.epoch = 9;
  Bridge bridge = bridge_with({device});

  Effects effects = describe(bridge, device);
  Result<Answer> answer = opened(device, effects);
  REQUIRE_OK(answer);
  CHECK(effects.send[0].to == kClose.source);
  CHECK_EQ(answer->header.type, PacketType::Ack);
  CHECK(answer->header.origin == kBridge);
  CHECK_EQ(answer->header.seq.epoch, kBridgeEpoch);
  CHECK_EQ(answer->header.peer_epoch, 9u);
  CHECK_EQ(answer->header.desc_hash, device.hash());
  CHECK_EQ(answer->header.ttl, 2);
  CHECK(answer->ack() == Ack{0x01020304});
}

TEST(bridge_turns_a_description_into_discovery_and_saves_it) {
  Device device = hall_device();
  Bridge bridge = bridge_with({device});

  Effects effects = describe(bridge, device);
  REQUIRE(effects.publish.size() == 1);
  CHECK_EQ(effects.publish[0].topic, kHallTopic);
  CHECK_EQ(effects.publish[0].payload, hall_payload(kTemperature + "," + kButton));
  CHECK(effects.publish[0].retain);
  CHECK(effects.publish[0].ordered);
  CHECK(effects.subscribe ==
        std::vector<std::string>{"espnow2mqtt/246f28a1b2c3/set/e2m_forget"});
  REQUIRE(effects.save.size() == 1);
  CHECK(effects.save[0].mac == device.mac);
  CHECK(effects.save[0].saved.key.bytes == device.key.bytes);
  CHECK_EQ(effects.save[0].saved.description, device.description);
}

TEST(bridge_publishes_report_values_and_events) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);

  Effects value = receive(bridge, device.report(Report{{{1, 21.5f}}}));
  CHECK_EQ(payload_on(value, kState), std::string(R"({"temperature":21.5})"));
  CHECK(value.save.empty());
  CHECK(!value.publish.back().retain);
  Result<Answer> answer = opened(device, value);
  REQUIRE_OK(answer);
  CHECK(answer->ack() == Ack{2});

  Effects event = receive(bridge, device.report(Report{{{2, EnumIndex{1}}}}));
  CHECK_EQ(payload_on(event, kEvent), std::string(R"({"event_type":"double"})"));
}

TEST(bridge_joins_a_description_from_parts_in_any_order) {
  Device device = hall_device();
  device.set(description_of_size(600));
  Bridge bridge = bridge_with({device});
  Result<std::vector<Bytes>> parts = split_description(device.description);
  REQUIRE_OK(parts);
  REQUIRE(parts->size() == 3);

  for (size_t part : {2, 0}) {
    Effects effects = receive(bridge, device.frame(PacketType::Describe, ByteView((*parts)[part])));
    CHECK(effects.publish.empty());
    CHECK(effects.save.empty());
    CHECK(opened(device, effects).ok());
  }
  Effects last = receive(bridge, device.frame(PacketType::Describe, ByteView((*parts)[1])));
  CHECK_EQ(last.publish.size(), 1u);
  REQUIRE(last.save.size() == 1);
  CHECK_EQ(last.save[0].saved.description, device.description);
}

TEST(bridge_republishes_an_unchanged_description_without_saving_it) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);

  Effects again = describe(bridge, device);
  CHECK(again.save.empty());
  CHECK(again.subscribe.empty());
  CHECK(again.unsubscribe.empty());
  CHECK_EQ(payload_on(again, kHallTopic), hall_payload(kTemperature + "," + kButton));
}

TEST(bridge_keeps_the_old_description_when_a_new_one_is_invalid) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  Device broken = device;
  broken.description.push_back(0);
  Effects refused = describe(bridge, broken);
  CHECK(refused.refused == Error::TrailingBytes);
  CHECK(refused.send.empty());
  CHECK(refused.save.empty());

  device.counter = broken.counter;
  CHECK_EQ(payload_on(receive(bridge, device.report(Report{{{1, 1.0f}}})), kState),
           std::string(R"({"temperature":1})"));
}

TEST(bridge_limits_what_a_description_can_hold) {
  Device device = hall_device();
  Bridge bridge = bridge_with({device});
  device.set(description_of_size(2048));
  REQUIRE(device.description.size() == 2048);
  CHECK_EQ(describe(bridge, device).save.size(), 1u);

  device.set(description_of_size(2049));
  REQUIRE(device.description.size() == 2049);
  CHECK(describe(bridge, device).refused == Error::TooLarge);

  device.set(description_of_size(2300));
  std::vector<Bytes> parts = device.describe();
  REQUIRE(parts.size() == 11);
  CHECK(receive(bridge, parts[0]).refused == Error::TooLarge);

  Description reserved = hall_node();
  reserved.entities[0].key = "e2m_forget";
  device.set(reserved);
  CHECK(describe(bridge, device).refused == Error::ReservedKey);
}

TEST(bridge_removes_an_entity_that_a_new_description_lacks) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);

  Description smaller = hall_node();
  smaller.entities.pop_back();
  device.set(smaller);
  Effects effects = describe(bridge, device);
  CHECK_EQ(effects.save.size(), 1u);
  REQUIRE(effects.publish.size() == 2);
  CHECK_EQ(effects.publish[0].payload,
           hall_payload(kTemperature + R"(,"button":{"platform":"event"})"));
  CHECK_EQ(effects.publish[1].payload, hall_payload(kTemperature));

  CHECK(receive(bridge, device.report(Report{{{2, EnumIndex{0}}}})).refused ==
        Error::UnknownEntity);
}

TEST(bridge_removes_a_component_before_it_changes_platform) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);

  Description changed = hall_node();
  changed.entities[1].kind = EntityKind::BinarySensor;
  device.set(changed);
  Effects effects = describe(bridge, device);
  REQUIRE(effects.publish.size() == 2);
  CHECK_EQ(effects.publish[0].payload,
           hall_payload(kTemperature + R"(,"button":{"platform":"event"})"));
  CHECK_EQ(effects.publish[1].payload,
           hall_payload(kTemperature +
                        R"(,"button":{"platform":"binary_sensor","name":"Button",)"
                        R"("unique_id":"espnow2mqtt_246f28a1b2c3_button",)"
                        R"("state_topic":"espnow2mqtt/246f28a1b2c3/state",)"
                        R"("value_template":"{{ value_json['button'] }}"})"));
}

TEST(bridge_updates_an_entity_in_place_when_the_platform_stays) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);

  Description changed = hall_node();
  changed.entities[0].kind = EntityKind::TextSensor;
  changed.entities.push_back(make_entity(3, EntityKind::Switch, "relay", "Relay"));
  device.set(changed);
  Effects effects = describe(bridge, device);
  CHECK_EQ(effects.publish.size(), 1u);
  CHECK(effects.subscribe == std::vector<std::string>{"espnow2mqtt/246f28a1b2c3/set/relay"});
  CHECK(effects.unsubscribe.empty());

  device.set(hall_node());
  CHECK(describe(bridge, device).unsubscribe ==
        std::vector<std::string>{"espnow2mqtt/246f28a1b2c3/set/relay"});
}

// Resends, replays and epochs

TEST(bridge_answers_a_resent_frame_without_publishing_it_again) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);

  Bytes frame = device.report(Report{{{2, EnumIndex{0}}}});
  Effects first = receive(bridge, frame);
  const Mac relay = {1, 2, 3, 4, 5, 6};
  Effects second = bridge.receive(frame, RadioInfo{relay, -40}, kNow);
  CHECK(topics(first) == std::vector<std::string>{kEvent});
  CHECK(second.publish.empty());
  CHECK(second.send.at(0).to == relay);

  Result<Answer> first_answer = opened(device, first);
  Result<Answer> second_answer = opened(device, second);
  REQUIRE_OK(first_answer);
  REQUIRE_OK(second_answer);
  CHECK(first_answer->header.seq < second_answer->header.seq);
  CHECK(second_answer->ack() == first_answer->ack());

  Bytes describe = device.describe()[0];
  CHECK_EQ(receive(bridge, describe).publish.size(), 1u);
  CHECK(receive(bridge, describe).publish.empty());
}

TEST(bridge_still_asks_for_a_description_when_an_unused_report_is_resent) {
  Device device = hall_device();
  Bridge bridge = bridge_with({device});
  Bytes frame = device.report(Report{{{1, 21.5f}}});
  receive(bridge, frame);

  Result<Answer> answer = opened(device, receive(bridge, frame));
  REQUIRE_OK(answer);
  CHECK(answer->ack().describe_again);
}

TEST(bridge_refuses_an_older_frame) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  Bytes older = device.report(Report{{{2, EnumIndex{0}}}});
  Bytes newer = device.report(Report{{{2, EnumIndex{1}}}});
  CHECK(!receive(bridge, older).publish.empty());
  CHECK(!receive(bridge, newer).publish.empty());

  Effects replayed = receive(bridge, older);
  CHECK(replayed.refused == Error::Replayed);
  CHECK(replayed.publish.empty());
  CHECK(replayed.send.empty());
}

TEST(bridge_forgets_a_forged_frame) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);

  Bytes genuine = device.report(Report{{{1, 21.5f}}});
  Bytes forged = genuine;
  forged.back() ^= 0x01;
  CHECK(receive(bridge, forged).refused == Error::AuthFailed);
  CHECK(topics(receive(bridge, genuine)) == std::vector<std::string>{kState});
}

TEST(bridge_refuses_frames_it_cannot_handle) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);

  Device stranger = other_device();
  CHECK(receive(bridge, stranger.report(Report{})).refused == Error::UnknownDevice);
  for (PacketType type : {PacketType::State, PacketType::Set, PacketType::Ack}) {
    CHECK(receive(bridge, device.frame(type, ByteView(Bytes(5, 0)))).refused ==
          Error::WrongDirection);
  }
  CHECK(receive(bridge, Bytes(40, 0)).refused == Error::BadMagic);
}

TEST(bridge_never_answers_a_report_that_it_dropped) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);

  Bytes malformed = device.frame(PacketType::Report, ByteView(check::hex("01 01 09")));
  for (int i = 0; i < 2; ++i) {
    Effects effects = receive(bridge, malformed);
    CHECK(effects.refused == Error::UnknownTag);
    CHECK(effects.send.empty());
  }
  CHECK(receive(bridge, device.report(Report{{{99, true}}})).refused == Error::UnknownEntity);
  CHECK(receive(bridge, malformed).refused == Error::Replayed);

  Bytes good = device.report(Report{{{1, 21.5f}}});
  CHECK_EQ(receive(bridge, good).publish.size(), 1u);
  CHECK(!receive(bridge, good).refused.has_value());
}

TEST(bridge_asks_to_resync_after_a_reboot_and_uses_nothing_old) {
  Device device = hall_device();
  Bridge before = ready_bridge(device);
  Bytes used = device.report(Report{{{2, EnumIndex{0}}}});
  Bytes lost = device.report(Report{{{2, EnumIndex{1}}}});
  CHECK(!receive(before, used).publish.empty());

  Bridge after(kBridge, kBridgeEpoch + 1, 0);
  after.restore({device.mac, {device.key, device.description}});
  connect(after);
  for (const Bytes& old : {lost, used}) {
    Effects effects = receive(after, old);
    CHECK(effects.refused == Error::OtherEpoch);
    CHECK(effects.publish.empty());
    Result<Answer> answer = opened(device, effects);
    REQUIRE_OK(answer);
    CHECK(answer->ack().resync);
    CHECK_EQ(answer->header.seq.epoch, kBridgeEpoch + 1);
    CHECK_EQ(answer->header.peer_epoch, device.epoch);
  }

  // The refused frames did not move the replay guard, so a lower counter works.
  device.peer_epoch = kBridgeEpoch + 1;
  device.counter = 0;
  CHECK(topics(receive(after, device.report(Report{{{1, 3.0f}}}))) ==
        (std::vector<std::string>{kDiagnostics, kState}));
}

TEST(bridge_stays_silent_right_after_it_booted) {
  Device device = hall_device();
  Bridge bridge(kBridge, kBridgeEpoch, 500);
  bridge.restore({device.mac, {device.key, device.description}});
  bridge.on_mqtt_connected();

  Bytes frame = device.report(Report{{{1, 1.0f}}});
  Effects early = receive(bridge, frame, 500 + kRequestLifetimeMs - 1);
  CHECK(early.refused == Error::JustBooted);
  CHECK(early.send.empty());
  CHECK_EQ(receive(bridge, frame, 500 + kRequestLifetimeMs).send.size(), 1u);
}

TEST(bridge_ignores_frames_while_mqtt_is_away) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  bridge.on_mqtt_disconnected();

  Bytes frame = device.report(Report{{{2, EnumIndex{0}}}});
  Effects away = receive(bridge, frame);
  CHECK(away.refused == Error::Offline);
  CHECK(away.send.empty());
  bridge.on_mqtt_connected();
  CHECK_EQ(payload_on(receive(bridge, frame), kEvent), std::string(R"({"event_type":"single"})"));
}

TEST(bridge_never_repeats_a_seq_across_devices) {
  Device first = hall_device();
  Device second = other_device();
  Bridge bridge = bridge_with({first, second});

  std::set<uint32_t> counters;
  for (int round = 0; round < 3; ++round) {
    for (Device* device : {&first, &second}) {
      Result<Answer> answer = opened(*device, receive(bridge, device->report(Report{})));
      REQUIRE_OK(answer);
      CHECK_EQ(answer->header.seq.epoch, kBridgeEpoch);
      counters.insert(answer->header.seq.counter);
    }
  }
  CHECK_EQ(counters.size(), 6u);
}

// MQTT connection

TEST(bridge_announces_itself_and_then_one_device_per_tick) {
  Device device = hall_device();
  Device silent = other_device();
  Bridge bridge(kBridge, kBridgeEpoch, 0);
  bridge.restore({device.mac, {device.key, device.description}});
  bridge.restore({silent.mac, {silent.key, {}}});
  CHECK(bridge.tick(kNow).publish.empty());

  Effects connected = bridge.on_mqtt_connected();
  CHECK(topics(connected) ==
        (std::vector<std::string>{"homeassistant/device/espnow2mqtt_bridge_3485180d0e0f/config",
                                  "espnow2mqtt/bridge/state"}));
  CHECK(connected.subscribe == (std::vector<std::string>{"espnow2mqtt/bridge/set/permit_join",
                                                         "espnow2mqtt/bridge/set/pairing_code"}));
  Effects announced = bridge.tick(kNow);
  CHECK_EQ(payload_on(announced, kHallTopic), hall_payload(kTemperature + "," + kButton));
  CHECK_EQ(announced.subscribe.size(), 1u);
  CHECK(bridge.tick(kNow).publish.empty());
  CHECK(bridge.tick(kNow).publish.empty());
}

TEST(bridge_announces_a_device_before_its_first_values) {
  Device device = hall_device();
  Bridge bridge(kBridge, kBridgeEpoch, 0);
  bridge.restore({device.mac, {device.key, device.description}});
  bridge.on_mqtt_connected();
  CHECK(topics(receive(bridge, device.report(Report{{{1, 1.0f}}}))) ==
        (std::vector<std::string>{kHallTopic, kDiagnostics, kState}));
  CHECK(bridge.tick(kNow).publish.empty());
}

TEST(bridge_drops_a_corrupted_saved_description) {
  Device device = hall_device();
  Bytes truncated = device.description;
  truncated.pop_back();
  Bytes altered = device.description;
  altered[1] ^= 0x20;

  for (const Bytes& corrupted : {truncated, altered}) {
    Bridge bridge(kBridge, kBridgeEpoch, 0);
    bridge.restore({device.mac, {device.key, corrupted}});
    connect(bridge);
    Effects effects = receive(bridge, device.report(Report{{{1, 21.5f}}}));
    CHECK(payload_on(effects, kState) == "(nothing)");
    Result<Answer> answer = opened(device, effects);
    REQUIRE_OK(answer);
    CHECK(answer->ack().describe_again);
    CHECK_EQ(describe(bridge, device).save.size(), 1u);
  }
}

// Calls and diagnostics

TEST(bridge_publishes_a_call_once) {
  Device device = hall_device();
  Bridge bridge = bridge_with({device});
  Bytes frame =
      device.frame(PacketType::Call, Call{"light.toggle", "light.desk", R"({"transition":1})"});
  Effects effects = receive(bridge, frame);
  REQUIRE(effects.publish.size() == 1);
  CHECK_EQ(effects.publish[0].topic, std::string("espnow2mqtt/246f28a1b2c3/call"));
  CHECK_EQ(effects.publish[0].payload,
           std::string(R"({"action":"light.toggle","entity_id":"light.desk",)"
                       R"("data":"{\"transition\":1}"})"));
  CHECK(!effects.publish[0].retain);
  CHECK(receive(bridge, frame).publish.empty());

  CHECK(receive(bridge, device.frame(PacketType::Call, ByteView(check::text("\x01x")))).refused ==
        Error::Truncated);
}

TEST(bridge_publishes_diagnostics_once_a_minute) {
  Device device = hall_device();
  Bridge bridge = bridge_with({device});
  describe(bridge, device);
  auto diagnostics = [&](uint64_t now, int rssi) {
    return payload_on(bridge.receive(device.report(Report{}), RadioInfo{device.mac, rssi}, now),
                      kDiagnostics);
  };
  CHECK_EQ(diagnostics(kNow, -61), std::string(R"({"rssi":-61,"loss":0})"));
  CHECK_EQ(diagnostics(kNow + 59999, -50), std::string("(nothing)"));
  device.counter += 7;  // seven packets that never arrived, after three that did
  CHECK_EQ(diagnostics(kNow + 60000, -70), std::string(R"({"rssi":-70,"loss":63})"));
}

TEST(loss_meter_forgets_old_losses_and_ignores_reboots) {
  LossMeter meter;
  meter.add(Seq{1, 5}, std::nullopt);
  meter.add(Seq{2, 900}, Seq{1, 5});
  CHECK_EQ(meter.percent(), 0u);
  meter.add(Seq{2, 1000000}, Seq{2, 900});
  CHECK(meter.percent() > 90);
  for (uint32_t i = 1; i < 2000; ++i) meter.add(Seq{2, 1000000 + i}, Seq{2, 1000000 + i - 1});
  CHECK_EQ(meter.percent(), 0u);
}
