#include <set>

#include "bridge_rig.h"

using namespace e2m;
using namespace rig;

namespace {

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

// The payload Home Assistant gets for a device named like hall_node().
// Without the entities that the library adds
std::string hall_only(const std::string& components) {
  return R"({"device":{"identifiers":["espnow2mqtt_246f28a1b2c3"],"name":"Hall node",)"
         R"("model":"HN-1","sw_version":"1.2.0",)"
         R"("via_device":"espnow2mqtt_bridge_3485180d0e0f"},)"
         R"("origin":{"name":"espnow2mqtt","sw_version":"0.49.0"},)"
         R"("availability":[{"topic":"espnow2mqtt/bridge/availability"},{"topic":)"
         R"("espnow2mqtt/246f28a1b2c3/reachable","value_template":)"
         R"("{{ 'offline' if value == 'offline' else 'online' }}"}],"availability_mode":"all",)"
         R"("components":{)" +
         components + "}}";
}

std::string hall_payload(const std::string& components) {
  return hall_only(components + "," + kLibraryEntities);
}

const std::string kTemperature =
    R"("temperature":{"platform":"sensor","name":"Temperature",)"
    R"("unique_id":"espnow2mqtt_246f28a1b2c3_temperature",)"
    R"("state_topic":"espnow2mqtt/246f28a1b2c3/state/temperature"})";
const std::string kButton =
    R"("button":{"platform":"event","name":"Button",)"
    R"("unique_id":"espnow2mqtt_246f28a1b2c3_button",)"
    R"("state_topic":"espnow2mqtt/246f28a1b2c3/event/button",)"
    R"("event_types":["single","double"],"availability":[{"topic":"espnow2mqtt/bridge/availability"}]})";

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

// What the bridge answers when it has nothing else to say
Ack wants_signals(uint32_t in_reply_to) {
  Ack ack{in_reply_to};
  ack.wants_signals = ack.takes_extras = true;
  return ack;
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
  Ack expected = wants_signals(0x01020304);
  expected.commands_waiting = true;  // so that it says Hello
  CHECK(answer->ack() == expected);
}

TEST(bridge_turns_a_description_into_discovery_and_saves_it) {
  Device device = hall_device();
  Bridge bridge(kBridge, kBridgeEpoch, 0);
  bridge.restore({device.mac, {device.key, {}}});
  // Without a description, the user can at least forget the device.
  const std::vector<std::string> subscribed = connect(bridge).subscribe;
  CHECK(std::count(subscribed.begin(), subscribed.end(),
                   "espnow2mqtt/246f28a1b2c3/set/+") == 1);
  own(bridge, device);

  Effects effects = describe(bridge, device);
  CHECK(topics(effects) == (std::vector<std::string>{reachable_topic(device.mac), kHallTopic}));
  REQUIRE(effects.publish.size() == 2);
  CHECK_EQ(effects.publish[1].payload, hall_payload(kTemperature + "," + kButton));
  CHECK(effects.publish[1].retain);
  CHECK(effects.publish[1].ordered);
  CHECK(effects.subscribe.empty());
  REQUIRE(effects.save.size() == 1);
  CHECK(effects.save[0].mac == device.mac);
  CHECK(effects.save[0].saved.key.bytes == device.key.bytes);
  CHECK_EQ(effects.save[0].saved.description, device.description);
}

TEST(bridge_publishes_report_values_and_events) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);

  Effects value = receive(bridge, device.report(Report{{{1, 21.5f}}}));
  CHECK_EQ(payload_on(value, kState), std::string("21.5"));
  CHECK(value.save.empty());
  CHECK(value.publish.back().retain);
  CHECK(!value.publish.back().ordered);
  Result<Answer> answer = opened(device, value);
  REQUIRE_OK(answer);
  CHECK_EQ(answer->ack().in_reply_to, 2u);
  CHECK(!answer->ack().describe_again && !answer->ack().resync);

  Effects event = receive(bridge, device.report(Report{{{2, EnumIndex{1}}}}));
  CHECK_EQ(payload_on(event, kEvent), std::string(R"({"event_type":"double"})"));
  CHECK(!event.publish.back().retain);
}

TEST(bridge_retains_only_values_that_do_not_expire) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  Description d = hall_node();
  d.expire_after_s = 60;
  d.entities.push_back(make_entity(3, EntityKind::Switch, "relay", "Relay"));
  device.set(d);
  Effects changed = describe(bridge, device);
  CHECK(topics(changed) == (std::vector<std::string>{kHallTopic, kState}));
  CHECK_EQ(payload_on(changed, kState), std::string());
  CHECK(changed.publish.back().retain);

  Effects report = receive(bridge, device.report(Report{{{1, 21.5f}, {3, true}}}));
  REQUIRE(report.publish.size() == 2);
  CHECK_EQ(report.publish[0].topic, kState);
  CHECK(!report.publish[0].retain);
  CHECK(report.publish[1].retain);

  // The switch stays, so its value does too.
  d.name = "Renamed";
  device.set(d);
  CHECK(topics(describe(bridge, device)) == std::vector<std::string>{kHallTopic});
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
  CHECK(topics(last) == (std::vector<std::string>{reachable_topic(device.mac), kHallTopic}));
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

TEST(bridge_takes_a_description_with_fields_that_it_does_not_know) {
  Device device = hall_device();
  // No product, and one extra of a later version with two bytes
  for (const uint8_t byte : check::hex("00 00000000  05 0200 abcd")) {
    device.description.push_back(byte);
  }
  Bridge bridge(kBridge, kBridgeEpoch, 0);
  bridge.restore({device.mac, {device.key, {}}});
  connect(bridge);
  own(bridge, device);

  Effects effects = describe(bridge, device);
  CHECK(!effects.refused);
  REQUIRE(effects.publish.size() == 2);
  CHECK_EQ(effects.publish[1].payload, hall_payload(kTemperature + "," + kButton));
  // It keeps the bytes as they came, because their hash is in every packet of the device
  REQUIRE(effects.save.size() == 1);
  CHECK_EQ(effects.save[0].saved.description, device.description);
  CHECK_EQ(payload_on(receive(bridge, device.report(Report{{{1, 1.0f}}})), kState),
           std::string("1"));

  // And reads them again after a restart
  Bridge restarted(kBridge, kBridgeEpoch + 1, 0);
  restarted.restore({device.mac, {device.key, device.description}});
  connect(restarted);
  own(restarted, device);
  device.peer_epoch = kBridgeEpoch + 1;
  CHECK_EQ(payload_on(receive(restarted, device.report(Report{{{1, 2.0f}}})), kState),
           std::string("2"));
}

TEST(bridge_keeps_the_old_description_when_a_new_one_is_invalid) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  Device broken = device;
  broken.description.push_back(0);
  Effects refused = describe(bridge, broken);
  CHECK(refused.refused == Error::Truncated);
  CHECK(refused.send.empty());
  CHECK(refused.save.empty());

  device.counter = broken.counter;
  CHECK_EQ(payload_on(receive(bridge, device.report(Report{{{1, 1.0f}}})), kState),
           std::string("1"));
}

TEST(bridge_limits_what_a_description_can_hold) {
  Device device = hall_device();
  Bridge bridge = bridge_with({device});
  device.set(description_of_size(4096));
  REQUIRE(device.description.size() == 4096);
  CHECK_EQ(describe(bridge, device).save.size(), 1u);

  device.set(description_of_size(4097));
  REQUIRE(device.description.size() == 4097);
  CHECK(describe(bridge, device).refused == Error::TooLarge);

  device.set(description_of_size(4400));
  std::vector<Bytes> parts = device.describe();
  REQUIRE(parts.size() == 21);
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
           hall_only(R"("button":{"platform":"event"})"));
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
           hall_only(R"("button":{"platform":"event"})"));
  CHECK_EQ(effects.publish[1].payload,
           hall_payload(kTemperature +
                        R"(,"button":{"platform":"binary_sensor","name":"Button",)"
                        R"("unique_id":"espnow2mqtt_246f28a1b2c3_button",)"
                        R"("state_topic":"espnow2mqtt/246f28a1b2c3/state/button"})"));
}

TEST(bridge_updates_an_entity_in_place_when_the_platform_stays) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);

  Description changed = hall_node();
  changed.entities[0].kind = EntityKind::TextSensor;
  changed.entities.push_back(make_entity(3, EntityKind::Switch, "relay", "Relay"));
  device.set(changed);
  Effects effects = describe(bridge, device);
  CHECK(topics(effects) == (std::vector<std::string>{kHallTopic, kState}));
  CHECK_EQ(payload_on(effects, kState), std::string());  // a number is no text
  // While the bridge listens, clearing the topic of the new control would be a command
  CHECK(effects.unsubscribe == std::vector<std::string>{"espnow2mqtt/246f28a1b2c3/set/+"});
  CHECK(effects.clear == (std::vector<std::string>{"espnow2mqtt/246f28a1b2c3/set/e2m_forget",
                                                   "espnow2mqtt/246f28a1b2c3/set/relay"}));
  CHECK(effects.subscribe == std::vector<std::string>{"espnow2mqtt/246f28a1b2c3/set/+"});

  device.set(hall_node());
  effects = describe(bridge, device);
  CHECK(effects.unsubscribe == std::vector<std::string>{"espnow2mqtt/246f28a1b2c3/set/relay"});
  CHECK(effects.clear.empty());
  CHECK(effects.subscribe.empty());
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

  Bridge after(kBridge, kBridgeEpoch + 1, kNow - 3000);
  after.restore({device.mac, {device.key, device.description}});
  connect(after);
  own(after, device);
  // The device has kRequestLifetimeMs for its next try, so it gets a new epoch
  for (const Bytes& old : {lost, used}) {
    Effects effects = receive(after, old);
    CHECK(effects.refused == Error::OtherEpoch);
    CHECK(effects.publish.empty());
    Result<Answer> answer = opened(device, effects);
    REQUIRE_OK(answer);
    CHECK(answer->ack().resync);
    CHECK_EQ(answer->header.seq.epoch, kBridgeEpoch + 2);
    CHECK_EQ(answer->header.peer_epoch, device.epoch);
  }

  // The refused frames did not move the replay guard, so a lower counter works.
  device.peer_epoch = kBridgeEpoch + 2;
  device.counter = 0;
  CHECK(topics(receive(after, device.report(Report{{{1, 3.0f}}}))) ==
        (std::vector<std::string>{kDiagnostics, kState}));
}

// Packets that somebody held back

TEST(a_press_that_was_held_back_does_nothing_when_it_arrives) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  // An attacker keeps the bridge from hearing these, and has them all
  const std::vector<Bytes> held = {
      device.report(Report{{{2, EnumIndex{0}}}}),
      device.report(Report{{{2, EnumIndex{1}}}}),
      device.report(Report{{{1, 1.0f}, {2, EnumIndex{0}}}}),
      device.frame(PacketType::Call, Call{"cover.open_cover", "cover.garage", ""}),
      device.frame(PacketType::Call, Call{"lock.unlock", "lock.front", ""}),
  };
  for (uint64_t later : {kNow + 1000, kNow + 5000, kNow + 60000, kNow + 8 * 3600 * 1000}) {
    for (const Bytes& frame : held) {
      const Effects effects = receive(bridge, frame, later);
      CHECK(effects.refused == Error::OtherEpoch);
      CHECK(effects.publish.empty());
      Result<Answer> answer = opened(device, effects);
      REQUIRE_OK(answer);
      CHECK(answer->ack().resync);
    }
    bridge.tick(later);
  }
}

TEST(a_picture_that_was_held_back_is_no_new_one) {
  Device device = hall_device();
  Description camera;
  camera.name = "Door";
  Entity lens;
  lens.id = 1;
  lens.kind = EntityKind::Picture;
  lens.key = "lens";
  lens.name = "Lens";
  camera.entities = {lens};
  device.set(camera);
  Bridge bridge = ready_bridge(device);
  auto piece = [&](uint32_t offset) {
    const Piece part{1, 0x12345678, 6, offset, {0xFF, 0xD8, 0xFF}};
    return device.frame(PacketType::Picture, ByteView(*encode(part)));
  };
  const Effects first = exchange(bridge, device, [&] { return piece(0); }, kNow + 1000);
  REQUIRE(!first.publish.empty());
  CHECK_EQ(first.publish.back().topic, std::string("espnow2mqtt/246f28a1b2c3/picture/lens"));
  // With the last piece, an attacker decides when the picture shows up
  const Bytes last = piece(3);
  for (uint64_t later : {kNow + 10000, kNow + 1800 * 1000}) {
    const Effects effects = receive(bridge, last, later);
    CHECK(effects.refused == Error::OtherEpoch);
    CHECK(effects.publish.empty());
  }
  const Effects again = exchange(bridge, device, [&] { return piece(3); }, kNow + 1800 * 1000);
  CHECK(!again.refused);
}

TEST(a_device_that_still_wants_it_seals_it_again_and_that_works) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  const uint64_t later = kNow + 3600 * 1000;
  const Bytes held = device.report(Report{{{2, EnumIndex{1}}}});
  auto press = [&] { return device.report(Report{{{2, EnumIndex{0}}}}); };
  const Effects used = exchange(bridge, device, press, later);
  CHECK_EQ(payload_on(used, kEvent), std::string(R"({"event_type":"single"})"));
  // Now the epoch is new, and the next press needs one exchange. Two seconds are nothing.
  CHECK_EQ(payload_on(receive(bridge, press(), later + 2000), kEvent),
           std::string(R"({"event_type":"single"})"));
  CHECK(receive(bridge, held, later + 2000).refused == Error::Replayed);
}

TEST(a_device_has_time_for_its_request_whatever_the_age_of_the_epoch) {
  Device device = hall_device();
  Device other = other_device();
  Bridge bridge = bridge_with({device, other});
  describe(bridge, device);
  describe(bridge, other);
  auto press = [&] { return device.report(Report{{{2, EnumIndex{0}}}}); };
  uint64_t now = kNow + 100000;
  for (int i = 0; i < 40; ++i, now += 700) {
    // The other one keeps the bridge busy, and gets the new epochs
    CHECK(!exchange(bridge, other, [&] { return other.report(Report{{{2, EnumIndex{0}}}}); }, now)
               .refused);
    const Effects stale = receive(bridge, press(), now);
    if (!stale.refused) continue;
    device.peer_epoch = opened(device, stale)->header.seq.epoch;
    CHECK(!receive(bridge, press(), now + kRequestLifetimeMs).refused);
    now += kRequestLifetimeMs;
  }
}

TEST(a_measurement_needs_no_second_exchange_but_an_old_one_is_not_used) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  auto measure = [&] { return device.report(Report{{{1, 21.0f}}}); };
  uint64_t now = kNow;
  // Each answer tells the device the newest epoch
  for (int i = 0; i < 40; ++i) {
    now += 10 * 60 * 1000;
    bridge.tick(now);
    const Effects effects = receive(bridge, measure(), now);
    REQUIRE(!effects.refused);
    device.peer_epoch = opened(device, effects)->header.seq.epoch;
  }
  const Bytes held = measure();
  for (int i = 0; i < 7; ++i) bridge.tick(now += 10 * 60 * 1000);
  const Effects late = receive(bridge, held, now);
  CHECK(late.refused == Error::OtherEpoch);
  CHECK(late.publish.empty());
  CHECK_EQ(payload_on(exchange(bridge, device, measure, now), kState), std::string("21"));
}

TEST(new_epochs_are_reserved_before_they_are_used) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  uint32_t reserved = kBridgeEpoch + kEpochBlock - 1;
  int reservations = 0;
  uint32_t last = 0;
  for (uint32_t i = 1; i <= 3 * kEpochBlock; ++i) {
    const uint64_t now = kNow + uint64_t{i} * 10000;
    const Effects effects = receive(bridge, device.report(Report{{{2, EnumIndex{0}}}}), now);
    if (effects.epoch) {
      CHECK_EQ(*effects.epoch, reserved + kEpochBlock);
      reserved = *effects.epoch;
      ++reservations;
    }
    Result<Answer> answer = opened(device, effects);
    REQUIRE_OK(answer);
    CHECK(answer->header.seq.epoch > last);
    CHECK(answer->header.seq.epoch <= reserved);
    last = answer->header.seq.epoch;
  }
  CHECK_EQ(reservations, 3);
}

TEST(the_epochs_never_wrap) {
  Device device = hall_device();
  const uint32_t first = UINT32_MAX - kEpochBlock + 1;
  device.peer_epoch = first;
  Bridge bridge(kBridge, first, kBooted);
  bridge.restore({device.mac, {device.key, device.description}});
  connect(bridge);
  for (uint32_t i = 1; i <= 2 * kEpochBlock; ++i) {
    const Effects effects = receive(bridge, device.report(Report{{{2, EnumIndex{0}}}}),
                                    kNow + uint64_t{i} * 10000);
    CHECK(!effects.epoch);
    REQUIRE(opened(device, effects)->header.seq.epoch >= first);
  }
}

TEST(bridge_stays_silent_right_after_it_booted) {
  Device device = hall_device();
  Bridge bridge(kBridge, kBridgeEpoch, 500);
  bridge.restore({device.mac, {device.key, device.description}});
  start(bridge, 500);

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
  bridge.on_mqtt_connected(kNow);
  CHECK(receive(bridge, frame).refused == Error::Offline);
  bridge.on_mqtt_message(kClaimTopic, claim_text({kBridge}), kNow);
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

TEST(bridge_claims_its_name_and_then_announces_one_device_per_tick) {
  Device device = hall_device();
  Device silent = other_device();
  Bridge bridge(kBridge, kBridgeEpoch, 0);
  bridge.restore({device.mac, {device.key, device.description}});
  bridge.restore({silent.mac, {silent.key, {}}});
  CHECK(bridge.tick(kNow).publish.empty());

  // The claim comes last, so that its echo follows the retained messages of the others
  Effects connected = bridge.on_mqtt_connected(kNow);
  CHECK(topics(connected) == std::vector<std::string>{kClaimTopic});
  CHECK(connected.subscribe ==
        (std::vector<std::string>{owner_topic(device.mac), may_read_topic(device.mac),
                                  reachable_topic(device.mac), owner_topic(silent.mac),
                                  may_read_topic(silent.mac), reachable_topic(silent.mac),
                                  kClaimTopic}));
  CHECK(bridge.tick(kNow).publish.empty());
  Effects claimed = bridge.on_mqtt_message(kClaimTopic, connected.publish[0].payload, kNow);
  CHECK(topics(claimed) == std::vector<std::string>{
                               "homeassistant/device/espnow2mqtt_bridge_3485180d0e0f/config"});
  CHECK(claimed.subscribe == (std::vector<std::string>{"espnow2mqtt/bridge/availability",
                                                       "espnow2mqtt/bridge/set/permit_join",
                                                       "espnow2mqtt/bridge/set/pairing_code",
                                                       "espnow2mqtt/bridge/set/try_link",
                                                       "espnow2mqtt/bridge/move",
                                                       "espnow2mqtt/bridge/set/time",
                                                       "espnow2mqtt/bridge/links",
                                     "espnow2mqtt/bridge/connections"}));
  Effects announced = bridge.tick(kNow);
  CHECK_EQ(payload_on(announced, kHallTopic), hall_payload(kTemperature + "," + kButton));
  CHECK_EQ(announced.subscribe.size(), 1u);
  CHECK(bridge.tick(kNow).publish.empty());
  CHECK(bridge.tick(kNow).publish.empty());
  CHECK(topics(bridge.tick(kNow + 3000)) == std::vector<std::string>{kBridgeStateTopic});
}

TEST(bridge_announces_a_device_before_its_first_values) {
  Device device = hall_device();
  Bridge bridge(kBridge, kBridgeEpoch, 0);
  bridge.restore({device.mac, {device.key, device.description}});
  start(bridge, kNow);
  CHECK(topics(receive(bridge, device.report(Report{{{1, 1.0f}}}))) ==
        (std::vector<std::string>{owner_topic(device.mac), reachable_topic(device.mac), kHallTopic,
                                  kDiagnostics, kState}));
  CHECK(bridge.tick(kNow).publish.empty());
}

TEST(bridge_repeats_the_newest_values_after_a_connect_but_no_event) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  receive(bridge, device.report(Report{{{1, 1.0f}, {2, EnumIndex{0}}}}));
  receive(bridge, device.report(Report{{{1, 2.0f}}}));

  bridge.on_mqtt_disconnected();
  Effects again = connect(bridge, kNow + 200000);
  CHECK_EQ(payload_on(again, kState), std::string("2"));
  CHECK_EQ(payload_on(again, kEvent), std::string("(nothing)"));
  const std::vector<std::string> order = topics(again);
  CHECK_EQ(std::count(order.begin(), order.end(), kState), 1);
  CHECK(std::find(order.begin(), order.end(), kHallTopic) <
        std::find(order.begin(), order.end(), kState));

  // That connection worked, so the next one doesn't need them
  bridge.tick(kNow + 200000);
  bridge.on_mqtt_disconnected();
  CHECK_EQ(payload_on(connect(bridge, kNow + 300000), kState), std::string("(nothing)"));
}

TEST(bridge_repeats_no_value_that_expires_and_is_old) {
  for (const uint32_t age : {20000u, 40000u}) {
    Description description = hall_node();
    description.expire_after_s = 60;
    Device device = hall_device();
    device.set(description);
    Bridge bridge = ready_bridge(device);
    receive(bridge, device.report(Report{{{1, 1.0f}}}));
    bridge.on_mqtt_disconnected();
    CHECK_EQ(payload_on(connect(bridge, kNow + age), kState),
             std::string(age < 30000 ? "1" : "(nothing)"));
  }
}

TEST(bridge_repeats_no_value_of_a_forgotten_device) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  receive(bridge, device.report(Report{{{1, 1.0f}}}));
  bridge.on_mqtt_message("espnow2mqtt/246f28a1b2c3/set/e2m_forget", "PRESS", kNow);
  CHECK_EQ(bridge.device_count(), 0u);
  bridge.tick(kNow + 100000);
  bridge.on_mqtt_disconnected();
  CHECK_EQ(payload_on(connect(bridge, kNow + 110000), kState), std::string("(nothing)"));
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
  CHECK_EQ(diagnostics(kNow, -61), std::string(R"({"rssi":-61,"loss":null,"route":"Bridge"})"));
  CHECK_EQ(diagnostics(kNow + 59999, -50), std::string("(nothing)"));
  device.counter += 7;  // seven packets of four sends that never arrived, after three that did
  CHECK_EQ(diagnostics(kNow + 60000, -70),
           std::string(R"({"rssi":-70,"loss":null,"route":"Bridge"})"));
  for (int i = 5; i < 20; ++i) diagnostics(kNow + 61000, -70);
  CHECK_EQ(diagnostics(kNow + 120000, -70),
           std::string(R"({"rssi":-70,"loss":58,"route":"Bridge"})"));  // 28 of 48
}

TEST(bridge_says_once_why_a_device_started) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  uint64_t now = kNow;
  const auto diagnostics = [&](const Hello& hello) {
    return payload_on(exchange(bridge, device, [&] { return device.hello(hello); }, now), kDiagnostics);
  };
  Hello hello;
  hello.start = StartReason::Crash;
  CHECK(diagnostics(hello).find(R"("start":"crash")") != std::string::npos);
  // At once also within the minute, because it says it only once
  now += 1000;
  hello.start = StartReason::Power;
  CHECK(diagnostics(hello).find(R"("start":"power")") != std::string::npos);
  // The messages after it don't repeat it
  now += 60000;
  CHECK(diagnostics(Hello{}).find("start") == std::string::npos);
  now += 60000;
  CHECK(payload_on(exchange(bridge, device, [&] { return device.report(Report{}); }, now),
                   kDiagnostics).find("start") == std::string::npos);
}

TEST(bridge_keeps_the_start_of_a_device_until_mqtt_is_back) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  uint64_t now = kNow + 5000;
  bridge.on_mqtt_disconnected();
  // The bridge answers, so the device has said it and won't say it again
  Hello hello;
  hello.start = StartReason::Brownout;
  const Effects offline = exchange(bridge, device, [&] { return device.hello(hello); }, now);
  CHECK_EQ(payload_on(offline, kDiagnostics), std::string("(nothing)"));
  CHECK(!offline.send.empty());

  now += 30000;
  connect(bridge, now);
  now += 1000;
  const Effects next = exchange(bridge, device, [&] { return device.hello(Hello{}); }, now);
  CHECK(payload_on(next, kDiagnostics).find(R"("start":"brownout")") != std::string::npos);
  now += 1000;
  const Effects later = exchange(bridge, device, [&] { return device.hello(Hello{}); }, now);
  CHECK_EQ(payload_on(later, kDiagnostics), std::string("(nothing)"));
}

TEST(bridge_passes_on_the_lines_of_a_log) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  Hello hello;
  // With a color for a terminal, and a text that was cut in the middle of a character
  hello.lines = {{LogLevel::Warning, "[sht4x] No answer at 21 \xC2\xB0""C"},
                 {LogLevel::Error, "\x1b[0;31m\"Tür\" kl\xC3"},
                 {LogLevel::Debug, "\xED\xA0\x80\xC0\x80\xE0\x80\x80\xF4\x90\x80\x80\xFF ok \xF0\x9F\x94\x8B"}};
  const Effects effects = exchange(bridge, device, [&] { return device.hello(hello); }, kNow);
  std::vector<std::string> lines;
  for (const Publish& p : effects.publish) {
    if (p.topic != "espnow2mqtt/246f28a1b2c3/log") continue;
    CHECK(!p.retain);
    lines.push_back(p.payload);
  }
  CHECK(lines == (std::vector<std::string>{
                     R"({"level":"warning","text":"[sht4x] No answer at 21 °C"})",
                     R"({"level":"error","text":"[0;31m\"Tür\" kl"})",
                     R"({"level":"debug","text":" ok 🔋"})",
                 }));
  // A Hello without lines says nothing
  const Effects quiet = exchange(bridge, device, [&] { return device.hello(Hello{}); }, kNow + 1000);
  CHECK_EQ(payload_on(quiet, "espnow2mqtt/246f28a1b2c3/log"), std::string("(nothing)"));
}

TEST(bridge_says_how_long_a_device_is_awake_and_how_often) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  uint64_t now = kNow;
  const auto told = [&](uint32_t wakes, uint32_t awake_ms) {
    Hello hello;
    hello.wakes = Wakes{wakes, awake_ms};
    const std::string message =
        payload_on(exchange(bridge, device, [&] { return device.hello(hello); }, now), kDiagnostics);
    const size_t at = message.find(",\"awake_ms");
    return at == std::string::npos ? message : message.substr(at);
  };
  // All since it got power, because the bridge has just started
  CHECK_EQ(told(100, 50000), std::string(R"(,"awake_ms":500,"wakes":100,"wakes_awake_ms":50000})"));
  // Not more often than a minute otherwise, but the next packet can be hours away
  now += 1000;
  CHECK_EQ(told(101, 50300), std::string(R"(,"awake_ms":300,"wakes_every_s":1,"wakes":101,"wakes_awake_ms":50300})"));
  now += 16 * 600 * 1000;
  CHECK_EQ(told(117, 50300 + 16 * 420),
           std::string(R"(,"awake_ms":420,"wakes_every_s":600,"wakes":117,"wakes_awake_ms":57020})"));
  now += 60000;
  CHECK(payload_on(exchange(bridge, device, [&] { return device.report(Report{}); }, now),
                   kDiagnostics).find(R"("awake_ms":420,"wakes_every_s":600)") != std::string::npos);

  // Somebody changed the battery
  now += 600 * 1000;
  CHECK_EQ(told(1, 700), std::string(R"(,"awake_ms":700,"wakes":1,"wakes_awake_ms":700})"));

  // Its new firmware never sleeps
  exchange(bridge, device, [&] { return device.hello({true, {}, {}}); }, now);
  now += 60000;
  CHECK(payload_on(exchange(bridge, device, [&] { return device.report(Report{}); }, now),
                   kDiagnostics).find("awake_ms") == std::string::npos);
}

TEST(an_old_packet_that_somebody_sends_again_does_not_count_as_loss) {
  Device device = hall_device();
  Bridge bridge = bridge_with({device});
  describe(bridge, device);
  auto diagnostics = [&](ByteView frame, uint64_t now) {
    return payload_on(bridge.receive(frame, RadioInfo{device.mac, -61}, now), kDiagnostics);
  };
  const Bytes first = device.report(Report{});
  diagnostics(first, kNow);
  for (int i = 0; i < 20; ++i) diagnostics(device.report(Report{}), kNow + 1000);
  CHECK_EQ(diagnostics(device.report(Report{}), kNow + 60000),
           std::string(R"({"rssi":-61,"loss":0,"route":"Bridge"})"));

  CHECK(bridge.receive(first, RadioInfo{device.mac, -61}, kNow + 61000).refused == Error::Replayed);
  // Else the packets between the old one and this one would look lost
  CHECK_EQ(diagnostics(device.report(Report{}), kNow + 120000),
           std::string(R"({"rssi":-61,"loss":0,"route":"Bridge"})"));
}

TEST(a_device_that_sleeps_since_its_last_firmware_no_longer_counts_as_awake) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  receive(bridge, device.hello({true, {}, {}}));
  uint64_t now = kNow + 60000;
  auto diagnostics = [&] {
    auto report = [&] { return device.report(Report{{{1, 21.5f}}}); };
    return payload_on(exchange(bridge, device, report, now), kDiagnostics);
  };
  CHECK(diagnostics().find(R"("awake":true)") != std::string::npos);

  // Without a control, it never says Hello
  device.epoch++;
  device.counter = 0;
  now += 10 * 60000;
  const std::string later = diagnostics();
  CHECK(later.find("rssi") != std::string::npos);
  CHECK(later.find("awake") == std::string::npos);
}

TEST(loss_meter_forgets_old_losses_and_ignores_reboots) {
  LossMeter meter;
  meter.add(Seq{1, 5}, 0);
  meter.add(Seq{2, 900}, 0);
  CHECK_EQ(meter.percent(), 0u);
  meter.add(Seq{2, 1000000}, 0);
  CHECK(meter.percent() > 90);
  for (uint32_t i = 1; i < 2000; ++i) meter.add(Seq{2, 1000000 + i}, 0);
  CHECK_EQ(meter.percent(), 0u);
}

TEST(one_lost_packet_never_looks_like_a_bad_connection) {
  for (uint32_t lost = 1; lost < 40; ++lost) {
    LossMeter meter;
    for (uint32_t i = 0; i < 60; ++i) {
      if (i == lost) continue;
      meter.add(Seq{1, i}, 0);
      if (meter.has_enough()) CHECK(meter.percent() < 20);  // where the ESP-NOW page turns red
    }
    CHECK(meter.has_enough());
  }
}

TEST(loss_meter_counts_the_copies_that_did_not_arrive) {
  LossMeter meter;
  meter.add(Seq{1, 0}, 0);
  for (uint32_t i = 1; i < 200; ++i) meter.add(Seq{1, i}, 3);  // each packet took 4 tries
  CHECK(meter.percent() >= 74 && meter.percent() <= 75);

  // All copies arrive when only the answers get lost. A relay repeats one.
  LossMeter answers;
  for (uint8_t tries : {0, 1, 1, 0, 2, 3}) answers.add(Seq{1, 1}, tries);
  CHECK_EQ(answers.percent(), 0u);
  answers.add(Seq{1, 2}, 1);
  answers.add(Seq{1, 2}, 3);
  CHECK_EQ(answers.percent(), 25u);  // 2 of 8

  // A search sends on the other channels, where the bridge can't hear it.
  LossMeter search;
  search.add(Seq{1, 1}, 0);
  search.add(Seq{1, 2}, 15);
  CHECK_EQ(search.percent(), 66u);  // 4 of 6

  // The packets of an update don't count, whether they arrive or not.
  LossMeter update;
  update.add(Seq{1, 1}, 0);
  update.skip(Seq{1, 2}, 3);
  update.skip(Seq{1, 50}, 2);
  update.skip(Seq{1, 50}, 3);
  update.add(Seq{1, 51}, 0);
  CHECK_EQ(update.percent(), 0u);
  update.add(Seq{1, 52}, 2);
  CHECK_EQ(update.percent(), 40u);  // 2 of 5

  // Nor does it hear anything while MQTT is away.
  LossMeter paused;
  paused.add(Seq{1, 1}, 0);
  paused.pause();
  paused.add(Seq{1, 50}, 15);
  CHECK_EQ(paused.percent(), 0u);

  // A device keeps trying while the bridge restarts.
  LossMeter restarted;
  restarted.add(Seq{1, 50}, 15);
  CHECK_EQ(restarted.percent(), 0u);
  restarted.add(Seq{1, 50}, 16);
  CHECK_EQ(restarted.percent(), 0u);
}

TEST(bridge_reads_the_tries_of_a_frame_without_treating_it_as_new) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  Bytes frame = device.report(Report{{{1, 21.5f}}});
  set_tries(frame, 1);
  CHECK_EQ(receive(bridge, frame).publish.size(), 1u);
  set_tries(frame, 2);
  Effects resent = receive(bridge, frame);
  CHECK(resent.publish.empty());
  CHECK_EQ(resent.send.size(), 1u);
  Header header = *peek_header(frame);
  CHECK_EQ(header.ttl, 2);
  CHECK_EQ(header.tries, 2);
  set_tries(frame, 40);
  header = *peek_header(frame);
  CHECK_EQ(header.ttl, 2);
  CHECK_EQ(header.tries, 15);
}

TEST(a_new_firmware_does_not_overtake_the_announcement_of_a_device) {
  Device first = hall_device(), second = other_device();
  Description d = hall_node();
  d.product = "hall";
  d.build = 1;
  Bridge bridge(kBridge, kBridgeEpoch, 0);
  for (Device* device : {&first, &second}) {
    device->set(d);
    bridge.restore({device->mac, {device->key, device->description}});
  }
  start(bridge, kNow);
  CHECK(payload_on(bridge.tick(kNow), kHallTopic) != "(nothing)");

  Manifest m;
  m.product = "hall";
  m.version = "2";
  m.build = 2;
  m.size = 1;
  const Bytes manifest = *encode(m);
  const Effects effects = bridge.on_mqtt_message(
      manifest_topic("hall"), std::string(manifest.begin(), manifest.end()), kNow);
  CHECK(topics(effects) == std::vector<std::string>{update_topic(first.mac)});
  CHECK(payload_on(bridge.tick(kNow), update_topic(second.mac)).find("2 (build 2)") !=
        std::string::npos);
}

TEST(bridge_switches_the_led_of_its_board) {
  const std::string kLed = "espnow2mqtt/bridge/set/led";
  Bridge bridge(kBridge, kBridgeEpoch, 0);
  CHECK(bridge.set_led(BridgeLed{}).publish.empty());
  const Effects started = start(bridge, 0);
  CHECK_EQ(std::count(started.subscribe.begin(), started.subscribe.end(), kLed), 1);
  bridge.tick(kNow);

  Effects on = bridge.on_mqtt_message(kLed, "ON", kNow);
  CHECK(on.led == true);
  CHECK(payload_on(on, kBridgeStateTopic).find(R"("led":"ON")") != std::string::npos);
  // An automation that repeats itself writes nothing to flash
  on = bridge.on_mqtt_message(kLed, "ON", kNow);
  CHECK(!on.led.has_value());
  CHECK_EQ(on.publish.size(), 1u);
  CHECK(bridge.on_mqtt_message(kLed, "on", kNow).refused == Error::BadValue);
  CHECK(bridge.on_mqtt_message(kLed, "OFF", kNow).led == false);

  Bridge without = bridge_with({});
  CHECK(!without.on_mqtt_message(kLed, "ON", kNow).led.has_value());
}

TEST(bridge_tells_the_pins_of_the_antenna) {
  Bridge bridge(kBridge, kBridgeEpoch, 0);
  CHECK(bridge.set_antenna({{3}, {14}}).publish.empty());
  start(bridge, 0);
  CHECK(payload_on(bridge.tick(kNow), kBridgeStateTopic).find(R"("antenna_low":[3],"antenna_high":[14]})") !=
        std::string::npos);
  Effects out = bridge.set_antenna({{3, 14}, {}});
  CHECK(topics(out) == std::vector<std::string>{kBridgeStateTopic});
  CHECK(payload_on(out, kBridgeStateTopic).find(R"("antenna_low":[3,14],"antenna_high":[]})") != std::string::npos);
  CHECK(payload_on(bridge.set_antenna({}), kBridgeStateTopic).find("antenna") == std::string::npos);
}

TEST(bridge_gets_an_led_while_it_runs) {
  const std::string kLed = "espnow2mqtt/bridge/set/led";
  const std::string kConfig = bridge_discovery_topic(kBridge);
  Bridge bridge = bridge_with({});
  Effects out = bridge.set_led(BridgeLed{false, 8, true});
  CHECK(out.subscribe == std::vector<std::string>{kLed});
  CHECK(payload_on(out, kConfig).find("Pair new devices") != std::string::npos);
  CHECK(payload_on(out, kConfig).find(kLed) != std::string::npos);
  CHECK(payload_on(out, kBridgeStateTopic).find(R"("led":"OFF","led_pin":8,"led_inverted":true})") !=
        std::string::npos);
  CHECK(bridge.on_mqtt_message(kLed, "ON", kNow).led == true);

  // Another pin for the same switch
  out = bridge.set_led(BridgeLed{false, 2});
  CHECK(topics(out) == std::vector<std::string>{kBridgeStateTopic});
  CHECK(out.subscribe.empty());

  out = bridge.set_led(std::nullopt);
  CHECK(out.unsubscribe == std::vector<std::string>{kLed});
  CHECK(payload_on(out, kConfig).find(R"("led":{"platform":"switch"})") != std::string::npos);
  CHECK(payload_on(out, kBridgeStateTopic).find("led") == std::string::npos);
  CHECK(!bridge.on_mqtt_message(kLed, "ON", kNow).led.has_value());
}

TEST(bridge_lets_home_assistant_change_whether_it_hears_long_range_mode) {
  const std::string kTopic = "espnow2mqtt/bridge/set/long_range";
  Bridge without(kBridge, kBridgeEpoch, kBooted);
  const Effects quiet = rig::start(without, kNow);
  CHECK_EQ(std::count(quiet.subscribe.begin(), quiet.subscribe.end(), kTopic), 0);

  Bridge bridge(kBridge, kBridgeEpoch, kBooted);
  bridge.can_hear_long_range(false);
  const Effects started = rig::start(bridge, kNow);
  CHECK_EQ(std::count(started.subscribe.begin(), started.subscribe.end(), kTopic), 1);
  CHECK(!bridge.on_mqtt_message(kTopic, "OFF", kNow).long_range.has_value());
  CHECK(bridge.on_mqtt_message(kTopic, "ON", kNow).long_range == true);
  CHECK(!bridge.on_mqtt_message(kTopic, "ON", kNow).long_range.has_value());
  CHECK(bridge.on_mqtt_message(kTopic, "on", kNow).refused == Error::BadValue);
}
