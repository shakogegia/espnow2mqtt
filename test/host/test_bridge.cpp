#include <set>

#include "check.h"
#include "espnow2mqtt/bridge.h"
#include "espnow2mqtt/report.h"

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

// Seals frames the way a device does.
struct Device {
  Mac mac;
  Key key;
  uint32_t epoch = 1;
  uint32_t counter = 0;
  Bytes description = {};

  uint16_t hash() const { return description_hash(description); }

  Bytes frame(PacketType type, ByteView payload) {
    Result<Bytes> sealed = seal(key, Header{type, mac, Seq{epoch, counter++}, kBridgeEpoch, hash(), 2}, payload);
    return sealed ? *sealed : Bytes();
  }

  Bytes report(const Report& report) {
    Result<Bytes> payload = encode(report);
    return payload ? frame(PacketType::Report, *payload) : Bytes();
  }

  std::vector<Bytes> describe() {
    std::vector<Bytes> frames;
    Result<std::vector<Bytes>> parts = split_description(description);
    if (!parts) return frames;
    for (const Bytes& part : *parts) frames.push_back(frame(PacketType::Describe, part));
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

Bridge bridge_with(const Device& device) {
  Bridge bridge(kBridge, kBridgeEpoch);
  bridge.add_device(device.mac, device.key, SavedDevice{});
  return bridge;
}

struct Reply {
  Header header;
  Ack ack;
};

// Opens a reply the way the device does.
Result<Reply> open_reply(const Device& device, const Result<Received>& received) {
  if (!received) return received.error();
  Result<Packet> packet = open(device.key, received->reply);
  if (!packet) return packet.error();
  Result<Ack> ack = decode_ack(packet->payload);
  if (!ack) return ack.error();
  return Reply{packet->header, *ack};
}

SavedDevice saved(const Bridge& bridge, const Device& device) {
  return bridge.saved(device.mac).value_or(SavedDevice{});
}

// Sends every part of the description. Returns the result of the last one.
Result<Received> describe(Bridge& bridge, Device& device) {
  Result<Received> last = Error::BadPart;
  for (const Bytes& frame : device.describe()) last = bridge.receive(frame);
  return last;
}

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

TEST(bridge_asks_for_a_description_when_it_has_none) {
  Device device = hall_device();
  Bridge bridge = bridge_with(device);

  Result<Received> received = bridge.receive(device.report(Report{{{1, 21.5f}}}));
  REQUIRE_OK(received);
  CHECK(received->device == device.mac);
  CHECK(received->discovery.empty());
  CHECK(received->messages.empty());
  CHECK(!received->description_changed);

  Result<Reply> reply = open_reply(device, received);
  REQUIRE_OK(reply);
  CHECK(reply->ack.describe_again);
  CHECK_EQ(reply->header.desc_hash, 0);
}

TEST(bridge_ack_names_the_packet_and_the_stored_description) {
  Device device = hall_device();
  device.counter = 0x01020304;
  Bridge bridge = bridge_with(device);

  Result<Reply> reply = open_reply(device, describe(bridge, device));
  REQUIRE_OK(reply);
  CHECK_EQ(reply->header.type, PacketType::Ack);
  CHECK(reply->header.origin == kBridge);
  CHECK_EQ(reply->header.seq.epoch, kBridgeEpoch);
  CHECK_EQ(reply->header.desc_hash, device.hash());
  CHECK_EQ(reply->header.ttl, 2);
  CHECK_EQ(reply->ack.in_reply_to, 0x01020304u);
  CHECK(!reply->ack.describe_again);
  CHECK(!reply->ack.commands_waiting);
}

TEST(bridge_turns_a_description_into_discovery) {
  Device device = hall_device();
  Bridge bridge = bridge_with(device);

  Result<Received> received = describe(bridge, device);
  REQUIRE_OK(received);
  CHECK(received->description_changed);
  CHECK(received->messages.empty());
  REQUIRE(received->discovery.size() == 1);
  CHECK_EQ(received->discovery[0].topic, kHallTopic);
  CHECK_EQ(received->discovery[0].payload, hall_payload(kTemperature + "," + kButton));

  CHECK_EQ(saved(bridge, device).description, device.description);
  CHECK(saved(bridge, device).last_seq == Seq{1, 0});
}

TEST(bridge_publishes_report_values_and_events) {
  Device device = hall_device();
  Bridge bridge = bridge_with(device);
  REQUIRE_OK(describe(bridge, device));

  Result<Received> value = bridge.receive(device.report(Report{{{1, 21.5f}}}));
  REQUIRE_OK(value);
  CHECK(value->discovery.empty());
  CHECK(!value->description_changed);
  REQUIRE(value->messages.size() == 1);
  CHECK_EQ(value->messages[0].topic, std::string("espnow2mqtt/246f28a1b2c3/state"));
  CHECK_EQ(value->messages[0].payload, std::string(R"({"temperature":21.5})"));
  Result<Reply> reply = open_reply(device, value);
  REQUIRE_OK(reply);
  CHECK(!reply->ack.describe_again);
  CHECK_EQ(reply->ack.in_reply_to, 1u);

  Result<Received> event = bridge.receive(device.report(Report{{{2, EnumIndex{1}}}}));
  REQUIRE_OK(event);
  REQUIRE(event->messages.size() == 1);
  CHECK_EQ(event->messages[0].topic, std::string("espnow2mqtt/246f28a1b2c3/event/button"));
  CHECK_EQ(event->messages[0].payload, std::string(R"({"event_type":"double"})"));
}

TEST(bridge_joins_a_description_from_parts_in_any_order) {
  Device device = hall_device();
  device.set(description_of_size(600));
  Bridge bridge = bridge_with(device);
  Result<std::vector<Bytes>> parts = split_description(device.description);
  REQUIRE_OK(parts);
  REQUIRE(parts->size() == 3);

  for (size_t part : {2, 0}) {
    Result<Received> received = bridge.receive(device.frame(PacketType::Describe, (*parts)[part]));
    REQUIRE_OK(received);
    CHECK(received->discovery.empty());
    CHECK(!received->description_changed);
    Result<Reply> reply = open_reply(device, received);
    REQUIRE_OK(reply);
    CHECK_EQ(reply->header.desc_hash, 0);
  }

  Result<Received> last = bridge.receive(device.frame(PacketType::Describe, (*parts)[1]));
  REQUIRE_OK(last);
  CHECK(last->description_changed);
  CHECK_EQ(last->discovery.size(), 1u);
  CHECK_EQ(saved(bridge, device).description, device.description);
}

TEST(bridge_republishes_an_unchanged_description) {
  Device device = hall_device();
  Bridge bridge = bridge_with(device);
  REQUIRE_OK(describe(bridge, device));

  Result<Received> again = describe(bridge, device);
  REQUIRE_OK(again);
  CHECK(!again->description_changed);
  REQUIRE(again->discovery.size() == 1);
  CHECK_EQ(again->discovery[0].payload, hall_payload(kTemperature + "," + kButton));
}

TEST(bridge_acks_a_resent_frame_without_publishing_it_again) {
  Device device = hall_device();
  Bridge bridge = bridge_with(device);
  REQUIRE_OK(describe(bridge, device));

  Bytes frame = device.report(Report{{{2, EnumIndex{0}}}});
  Result<Received> first = bridge.receive(frame);
  Result<Received> second = bridge.receive(frame);
  REQUIRE_OK(first);
  REQUIRE_OK(second);
  CHECK_EQ(first->messages.size(), 1u);
  CHECK(second->messages.empty());

  Result<Reply> first_reply = open_reply(device, first);
  Result<Reply> second_reply = open_reply(device, second);
  REQUIRE_OK(first_reply);
  REQUIRE_OK(second_reply);
  CHECK(first_reply->header.seq < second_reply->header.seq);
  CHECK(second_reply->ack == first_reply->ack);
}

TEST(bridge_acks_a_resent_describe_without_publishing_it_again) {
  Device device = hall_device();
  Bridge bridge = bridge_with(device);
  Bytes frame = device.describe()[0];
  REQUIRE_OK(bridge.receive(frame));

  Result<Received> second = bridge.receive(frame);
  REQUIRE_OK(second);
  CHECK(second->discovery.empty());
  CHECK(!second->description_changed);
}

TEST(bridge_still_asks_for_a_description_when_an_unused_report_is_resent) {
  Device device = hall_device();
  Bridge bridge = bridge_with(device);
  Bytes frame = device.report(Report{{{1, 21.5f}}});
  REQUIRE_OK(bridge.receive(frame));

  Result<Reply> reply = open_reply(device, bridge.receive(frame));
  REQUIRE_OK(reply);
  CHECK(reply->ack.describe_again);
}

TEST(bridge_refuses_an_older_frame) {
  Device device = hall_device();
  Bridge bridge = bridge_with(device);
  REQUIRE_OK(describe(bridge, device));
  Bytes older = device.report(Report{{{2, EnumIndex{0}}}});
  Bytes newer = device.report(Report{{{2, EnumIndex{1}}}});
  REQUIRE_OK(bridge.receive(older));
  REQUIRE_OK(bridge.receive(newer));

  CHECK_ERROR(bridge.receive(older), Error::Replayed);
  CHECK(saved(bridge, device).last_seq == Seq{1, 2});
}

TEST(bridge_forgets_a_forged_frame) {
  Device device = hall_device();
  Bridge bridge = bridge_with(device);
  REQUIRE_OK(describe(bridge, device));

  Bytes genuine = device.report(Report{{{1, 21.5f}}});
  Bytes forged = genuine;
  forged.back() ^= 0x01;
  CHECK_ERROR(bridge.receive(forged), Error::AuthFailed);

  Result<Received> received = bridge.receive(genuine);
  REQUIRE_OK(received);
  CHECK_EQ(received->messages.size(), 1u);
}

TEST(bridge_refuses_frames_it_cannot_handle) {
  Device device = hall_device();
  Bridge bridge = bridge_with(device);
  REQUIRE_OK(describe(bridge, device));

  Device stranger = other_device();
  CHECK_ERROR(bridge.receive(stranger.report(Report{})), Error::UnknownDevice);
  CHECK(!bridge.saved(stranger.mac).has_value());

  for (PacketType type : {PacketType::State, PacketType::Set, PacketType::Ack}) {
    CHECK_ERROR(bridge.receive(device.frame(type, Bytes(5, 0))), Error::WrongDirection);
  }

  std::optional<Seq> before = saved(bridge, device).last_seq;
  for (PacketType type : {PacketType::Hello, PacketType::Call}) {
    CHECK_ERROR(bridge.receive(device.frame(type, Bytes())), Error::Unsupported);
  }
  Result<Bytes> pair =
      frame_plain(Header{PacketType::PairReq, device.mac, Seq{9, 9}, 0, 0, 2}, Bytes(32, 1));
  REQUIRE_OK(pair);
  CHECK_ERROR(bridge.receive(*pair), Error::Unsupported);
  CHECK(saved(bridge, device).last_seq == before);

  CHECK_ERROR(bridge.receive(Bytes(40, 0)), Error::BadMagic);
}

TEST(bridge_never_acks_a_report_that_it_dropped) {
  Device device = hall_device();
  Bridge bridge = bridge_with(device);
  REQUIRE_OK(describe(bridge, device));

  Bytes malformed = device.frame(PacketType::Report, check::hex("01 01 09"));
  CHECK_ERROR(bridge.receive(malformed), Error::UnknownTag);
  CHECK_ERROR(bridge.receive(malformed), Error::UnknownTag);
  CHECK(saved(bridge, device).last_seq == Seq{1, 1});

  CHECK_ERROR(bridge.receive(device.report(Report{{{99, true}}})), Error::UnknownEntity);
  CHECK_ERROR(bridge.receive(malformed), Error::Replayed);

  Bytes good = device.report(Report{{{1, 21.5f}}});
  Result<Received> received = bridge.receive(good);
  REQUIRE_OK(received);
  CHECK_EQ(received->messages.size(), 1u);
  CHECK(bridge.receive(good).ok());
}

TEST(bridge_keeps_the_old_description_when_a_new_one_is_invalid) {
  Device device = hall_device();
  Bridge bridge = bridge_with(device);
  REQUIRE_OK(describe(bridge, device));
  Bytes good = device.description;

  device.description.push_back(0);
  CHECK_ERROR(describe(bridge, device), Error::TrailingBytes);
  CHECK_EQ(saved(bridge, device).description, good);

  Result<Reply> reply = open_reply(device, bridge.receive(device.report(Report{{{1, 1.0f}}})));
  REQUIRE_OK(reply);
  CHECK(reply->ack.describe_again);
}

TEST(bridge_refuses_a_description_over_2048_bytes) {
  Device device = hall_device();
  Bridge bridge = bridge_with(device);

  device.set(description_of_size(2048));
  REQUIRE(device.description.size() == 2048);
  Result<Received> largest = describe(bridge, device);
  REQUIRE_OK(largest);
  CHECK(largest->description_changed);
  Bytes stored = device.description;

  device.set(description_of_size(2049));
  REQUIRE(device.description.size() == 2049);
  CHECK_ERROR(describe(bridge, device), Error::TooLarge);
  CHECK_EQ(saved(bridge, device).description, stored);

  device.set(description_of_size(2300));
  std::vector<Bytes> parts = device.describe();
  REQUIRE(parts.size() == 11);
  CHECK_ERROR(bridge.receive(parts[0]), Error::TooLarge);
}

TEST(bridge_removes_an_entity_that_a_new_description_lacks) {
  Device device = hall_device();
  Bridge bridge = bridge_with(device);
  REQUIRE_OK(describe(bridge, device));

  Description smaller = hall_node();
  smaller.entities.pop_back();
  device.set(smaller);
  Result<Received> received = describe(bridge, device);
  REQUIRE_OK(received);
  CHECK(received->description_changed);
  REQUIRE(received->discovery.size() == 2);
  CHECK_EQ(received->discovery[0].topic, kHallTopic);
  CHECK_EQ(received->discovery[0].payload,
           hall_payload(kTemperature + R"(,"button":{"platform":"event"})"));
  CHECK_EQ(received->discovery[1].topic, kHallTopic);
  CHECK_EQ(received->discovery[1].payload, hall_payload(kTemperature));

  CHECK_ERROR(bridge.receive(device.report(Report{{{2, EnumIndex{0}}}})), Error::UnknownEntity);
}

TEST(bridge_removes_a_component_before_it_changes_platform) {
  Device device = hall_device();
  Bridge bridge = bridge_with(device);
  REQUIRE_OK(describe(bridge, device));

  Description changed = hall_node();
  changed.entities[1].kind = EntityKind::BinarySensor;
  device.set(changed);
  Result<Received> received = describe(bridge, device);
  REQUIRE_OK(received);
  REQUIRE(received->discovery.size() == 2);
  CHECK_EQ(received->discovery[0].payload,
           hall_payload(kTemperature + R"(,"button":{"platform":"event"})"));
  CHECK_EQ(received->discovery[1].payload,
           hall_payload(kTemperature +
                        R"(,"button":{"platform":"binary_sensor","name":"Button",)"
                        R"("unique_id":"espnow2mqtt_246f28a1b2c3_button",)"
                        R"("state_topic":"espnow2mqtt/246f28a1b2c3/state",)"
                        R"("value_template":"{{ value_json['button'] }}"})"));
}

TEST(bridge_updates_an_entity_in_place_when_the_platform_stays) {
  Device device = hall_device();
  Bridge bridge = bridge_with(device);
  REQUIRE_OK(describe(bridge, device));

  Description changed = hall_node();
  changed.entities[0].kind = EntityKind::TextSensor;
  changed.entities.push_back(make_entity(3, EntityKind::Switch, "relay", "Relay"));
  device.set(changed);
  Result<Received> received = describe(bridge, device);
  REQUIRE_OK(received);
  CHECK(received->description_changed);
  CHECK_EQ(received->discovery.size(), 1u);
}

TEST(bridge_discovery_lists_the_bridge_then_every_described_device) {
  Device device = hall_device();
  Device silent = other_device();
  Bridge bridge = bridge_with(device);
  bridge.add_device(silent.mac, silent.key, SavedDevice{});
  REQUIRE_OK(describe(bridge, device));
  Description smaller = hall_node();
  smaller.entities.pop_back();
  device.set(smaller);
  REQUIRE_OK(describe(bridge, device));

  std::vector<Message> discovery = bridge.discovery();
  REQUIRE(discovery.size() == 2);
  CHECK_EQ(discovery[0].topic,
           std::string("homeassistant/device/espnow2mqtt_bridge_3485180d0e0f/config"));
  CHECK_EQ(discovery[1].topic, kHallTopic);
  CHECK_EQ(discovery[1].payload, hall_payload(kTemperature));
}

TEST(bridge_continues_from_saved_state_after_a_restart) {
  Device device = hall_device();
  Bridge before = bridge_with(device);
  REQUIRE_OK(describe(before, device));
  Bytes old_frame = device.report(Report{{{1, 1.0f}}});
  REQUIRE_OK(before.receive(old_frame));
  Bytes last_frame = device.report(Report{{{1, 2.0f}}});
  Result<Reply> last_reply = open_reply(device, before.receive(last_frame));
  REQUIRE_OK(last_reply);

  Bridge after(kBridge, kBridgeEpoch + 1);
  after.add_device(device.mac, device.key, saved(before, device));
  CHECK_EQ(after.discovery().size(), 2u);
  CHECK_ERROR(after.receive(old_frame), Error::Replayed);

  Result<Received> resent = after.receive(last_frame);
  REQUIRE_OK(resent);
  CHECK(resent->messages.empty());

  Result<Received> received = after.receive(device.report(Report{{{1, 3.0f}}}));
  REQUIRE_OK(received);
  REQUIRE(received->messages.size() == 1);
  CHECK_EQ(received->messages[0].payload, std::string(R"({"temperature":3})"));
  Result<Reply> reply = open_reply(device, received);
  REQUIRE_OK(reply);
  CHECK(!reply->ack.describe_again);
  CHECK(last_reply->header.seq < reply->header.seq);
}

TEST(bridge_drops_a_corrupted_saved_description) {
  Device device = hall_device();
  Bytes truncated = device.description;
  truncated.pop_back();
  Bytes altered = device.description;
  altered[1] ^= 0x20;

  for (const Bytes& corrupted : {truncated, altered}) {
    Bridge bridge(kBridge, kBridgeEpoch);
    bridge.add_device(device.mac, device.key, SavedDevice{std::nullopt, corrupted});
    Result<Received> received = bridge.receive(device.report(Report{{{1, 21.5f}}}));
    REQUIRE_OK(received);
    CHECK(received->messages.empty());
    Result<Reply> reply = open_reply(device, received);
    REQUIRE_OK(reply);
    CHECK(reply->ack.describe_again);
    Result<Received> described = describe(bridge, device);
    REQUIRE_OK(described);
    CHECK(described->description_changed);
  }

  Bridge bridge(kBridge, kBridgeEpoch);
  bridge.add_device(device.mac, device.key, SavedDevice{Seq{1, 7}, truncated});
  CHECK(saved(bridge, device).description.empty());
  CHECK(saved(bridge, device).last_seq == Seq{1, 7});
}

TEST(bridge_never_repeats_a_seq_across_devices) {
  Device first = hall_device();
  Device second = other_device();
  Bridge bridge = bridge_with(first);
  bridge.add_device(second.mac, second.key, SavedDevice{});

  std::set<uint32_t> counters;
  for (int round = 0; round < 3; ++round) {
    for (Device* device : {&first, &second}) {
      Result<Reply> reply = open_reply(*device, bridge.receive(device->report(Report{})));
      REQUIRE_OK(reply);
      CHECK_EQ(reply->header.seq.epoch, kBridgeEpoch);
      counters.insert(reply->header.seq.counter);
    }
  }
  CHECK_EQ(counters.size(), 6u);
}
