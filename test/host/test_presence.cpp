#include <cmath>

#include "bridge_rig.h"

using namespace rig;

namespace {

const std::string kWhere = "espnow2mqtt/246f28a1b2c3/state/keys";
constexpr uint64_t kMinute = 60 * 1000;

Description keys(float away_after = 600) {
  Description d;
  d.name = "Keys";
  d.entities = {make_entity(1, EntityKind::Presence, "keys", "Keys")};
  d.entities[0].range = Range{0, away_after, 0};
  return d;
}

struct Keys {
  Device device = hall_device();
  Bridge bridge = bridge_with({device});

  Keys() {
    device.set(keys());
    describe(bridge, device);
  }

  // The device wakes, and the bridge tells Home Assistant what is new.
  std::string wake(uint64_t now) {
    return payload_on(exchange(bridge, device, [&] { return device.hello(); }, now), kWhere);
  }
  std::string wait(uint64_t now) { return payload_on(bridge.tick(now), kWhere); }
};

const std::string kNothing = "(nothing)";

}  // namespace

TEST(a_device_is_home_until_it_has_been_silent_for_some_time) {
  Keys keys;
  CHECK_EQ(keys.wake(kNow), std::string("home"));
  CHECK_EQ(keys.wake(kNow + 5 * kMinute), kNothing);  // that isn't new
  CHECK_EQ(keys.wait(kNow + 15 * kMinute - 1), kNothing);
  CHECK_EQ(keys.wait(kNow + 15 * kMinute), std::string("not_home"));
  CHECK_EQ(keys.wait(kNow + 16 * kMinute), kNothing);
  CHECK_EQ(keys.wake(kNow + 20 * kMinute), std::string("home"));
}

TEST(nobody_leaves_because_the_bridge_was_away) {
  Keys keys;
  keys.wake(kNow);
  keys.bridge.on_mqtt_disconnected();
  const uint64_t later = kNow + 60 * kMinute;
  for (uint64_t now = kNow + kMinute; now < later; now += kMinute) {
    CHECK_EQ(keys.wait(now), kNothing);
  }
  Effects connected = connect(keys.bridge, later);
  own(keys.bridge, keys.device);
  CHECK_EQ(payload_on(connected, kWhere), kNothing);
  CHECK_EQ(keys.wait(later + 4 * kMinute), kNothing);
  CHECK_EQ(keys.wake(later + 5 * kMinute), std::string("home"));
  CHECK_EQ(keys.wait(later + 14 * kMinute), kNothing);
  CHECK_EQ(keys.wait(later + 15 * kMinute), std::string("not_home"));
}

TEST(a_bridge_that_starts_first_listens_for_the_device) {
  Device device = hall_device();
  device.set(keys());
  Bridge bridge(kBridge, kBridgeEpoch, kBooted);
  bridge.restore({device.mac, {device.key, device.description}});
  connect(bridge);
  own(bridge, device);
  CHECK_EQ(payload_on(bridge.tick(kNow + 9 * kMinute), kWhere), kNothing);
  CHECK_EQ(payload_on(bridge.tick(kNow + 10 * kMinute), kWhere), std::string("not_home"));
}

TEST(a_device_that_pairs_is_home) {
  Joiner joiner;
  joiner.device.set(keys());
  Bridge bridge = bridge_with({});
  for (uint64_t now : {kNow, kNow + 60 * kMinute}) {  // the second time with the same description
    bridge.on_mqtt_message("espnow2mqtt/bridge/set/permit_join", "ON", now);
    joiner.device.peer_epoch = 0;
    REQUIRE_OK(joiner.accept(receive(bridge, joiner.request(), now)));
    Result<Answer> resync = opened(joiner.device, describe(bridge, joiner.device, now));
    REQUIRE_OK(resync);
    joiner.device.peer_epoch = resync->header.seq.epoch;
    CHECK_EQ(payload_on(describe(bridge, joiner.device, now), kWhere), std::string("home"));
    CHECK_EQ(payload_on(bridge.tick(now + 10 * kMinute), kWhere), std::string("not_home"));
  }
}

TEST(an_old_packet_brings_nobody_home) {
  Keys keys;
  const Bytes kept = keys.device.hello();  // which the bridge never got
  const Effects late = receive(keys.bridge, kept, kNow + 30 * kMinute);
  CHECK(late.refused == Error::OtherEpoch);
  CHECK_EQ(payload_on(late, kWhere), kNothing);
}

TEST(only_the_bridge_says_who_is_home) {
  Keys keys;
  const Effects effects = receive(keys.bridge, keys.device.report(Report{{{1, std::string("home")}}}));
  CHECK(effects.refused == Error::BadValue);
}

TEST(the_presence_stays_while_the_bridge_is_off) {
  const std::string payload = discovery_payload(kClose.source, {kBridge}, keys());
  CHECK(payload.find(R"("platform":"device_tracker","name":"Keys","unique_id":"espnow2mqtt_246f28a1b2c3_keys",)"
                     R"("state_topic":")" + kWhere + R"(","source_type":"router","availability_topic":")" +
                     kWhere + R"(","availability_template":"online"})") != std::string::npos);
}

TEST(a_presence_needs_a_time_that_makes_sense) {
  CHECK(bool(encode(keys(10))));
  for (float bad : {0.0f, 9.0f, -1.0f, NAN, INFINITY, 1e9f}) {
    CHECK_ERROR(encode(keys(bad)), Error::MissingRange);
  }
  Description without = keys();
  without.entities[0].range.reset();
  CHECK_ERROR(encode(without), Error::MissingRange);
}

TEST(forget_and_a_new_description_end_the_presence) {
  Keys keys;
  keys.wake(kNow);
  Description other = ::keys();
  other.entities[0].kind = EntityKind::Switch;
  other.entities[0].range.reset();
  keys.device.set(other);
  CHECK_EQ(payload_on(describe(keys.bridge, keys.device), kWhere), std::string(""));
  CHECK_EQ(keys.wait(kNow + 60 * kMinute), kNothing);
}
