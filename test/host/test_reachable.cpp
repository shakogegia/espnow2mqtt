#include "bridge_rig.h"

using namespace rig;

namespace {

const std::string kReachable = "espnow2mqtt/246f28a1b2c3/reachable";
const std::string kNothing = "(nothing)";
constexpr uint64_t kMinute = 60 * 1000;
const Hello kAlwaysOn = {true, std::nullopt, {}};

struct Node {
  Device device = hall_device();
  Bridge bridge = bridge_with({device});

  explicit Node(uint16_t expire_after_s = 0) {
    Description description = hall_node();
    description.expire_after_s = expire_after_s;
    device.set(description);
    describe(bridge, device);
  }

  std::string say(const Hello& hello, uint64_t now) {
    return payload_on(exchange(bridge, device, [&] { return device.hello(hello); }, now),
                      kReachable);
  }
  std::string report(uint64_t now) {
    return payload_on(
        exchange(bridge, device, [&] { return device.report(Report{{{1, 1.0f}}}); }, now),
        kReachable);
  }
  std::string wait(uint64_t now) { return payload_on(bridge.tick(now), kReachable); }
};

// Another bridge with the same memory. The broker still has `retained`.
Bridge rebooted(const Device& device, const char* retained, uint64_t now, Effects& effects) {
  Bridge bridge(kBridge, kBridgeEpoch + 1000, now - 5500);
  bridge.restore({device.mac, {device.key, device.description}});
  Effects asked = bridge.on_mqtt_connected(now);
  if (retained) bridge.on_mqtt_message(kReachable, retained, now);
  own(bridge, device);
  effects = bridge.on_mqtt_message(kClaimTopic, asked.publish.back().payload, now);
  for (int i = 0; i < 5; ++i) {
    Effects more = bridge.tick(now);
    effects.publish.insert(effects.publish.end(), more.publish.begin(), more.publish.end());
  }
  return bridge;
}

}  // namespace

TEST(a_device_that_is_always_on_is_gone_after_five_minutes_of_silence) {
  Node node;
  CHECK_EQ(node.say(kAlwaysOn, kNow), std::string("awake"));
  CHECK_EQ(node.say(kAlwaysOn, kNow + kMinute), kNothing);  // that isn't new
  CHECK_EQ(node.wait(kNow + 6 * kMinute - 1), kNothing);
  CHECK_EQ(node.wait(kNow + 6 * kMinute), std::string("offline"));
  CHECK_EQ(node.wait(kNow + 7 * kMinute), kNothing);
  CHECK_EQ(node.say(kAlwaysOn, kNow + 20 * kMinute), std::string("awake"));
  CHECK_EQ(node.wait(kNow + 25 * kMinute), std::string("offline"));
}

TEST(a_device_that_sleeps_is_gone_after_its_expiry_time) {
  Node node(900);
  CHECK_EQ(node.report(kNow), kNothing);  // the bridge said so with the description
  CHECK_EQ(node.wait(kNow + 15 * kMinute - 1), kNothing);
  CHECK_EQ(node.wait(kNow + 15 * kMinute), std::string("offline"));
  CHECK_EQ(node.report(kNow + 16 * kMinute), std::string("online"));
}

TEST(a_door_contact_can_be_silent_for_months) {
  Node node;
  node.say({}, kNow);
  for (uint64_t day = 1; day < 100; ++day) {
    CHECK_EQ(node.wait(kNow + day * 24 * 60 * kMinute), kNothing);
  }
}

TEST(a_device_that_begins_to_sleep_can_be_silent) {
  Node node;
  node.say(kAlwaysOn, kNow);
  CHECK_EQ(node.say({}, kNow + kMinute), std::string("online"));
  CHECK_EQ(node.wait(kNow + 60 * kMinute), kNothing);
  // A firmware without controls never says Hello
  node.say(kAlwaysOn, kNow + 61 * kMinute);
  CHECK_EQ(node.report(kNow + 65 * kMinute), std::string("online"));
  CHECK_EQ(node.wait(kNow + 120 * kMinute), kNothing);
}

TEST(a_device_is_there_before_its_values_and_its_entities) {
  Node node;
  node.say(kAlwaysOn, kNow);
  node.wait(kNow + 5 * kMinute);
  Effects back = exchange(node.bridge, node.device,
                          [&] { return node.device.report(Report{{{1, 1.0f}}}); },
                          kNow + 6 * kMinute);
  const std::vector<std::string> order = topics(back);
  const auto there = std::find(order.begin(), order.end(), kReachable);
  CHECK(there < std::find(order.begin(), order.end(), kState));

  Node fresh;  // which a bridge without its description says again
  Bridge bridge = bridge_with({fresh.device});
  const Effects described = describe(bridge, fresh.device);
  CHECK(topics(described) == (std::vector<std::string>{kReachable, kHallTopic}));
  CHECK_EQ(described.publish[0].payload, std::string("online"));
  CHECK(described.publish[0].retain && described.publish[0].ordered);
}

TEST(a_bridge_that_was_away_listens_before_it_says_that_a_device_is_gone) {
  Node node;
  node.say(kAlwaysOn, kNow);
  node.bridge.on_mqtt_disconnected();
  const uint64_t later = kNow + 60 * kMinute;
  CHECK_EQ(node.wait(later - kMinute), kNothing);
  start(node.bridge, later);
  own(node.bridge, node.device);
  for (uint64_t now = later; now < later + 5 * kMinute; now += kMinute) {
    CHECK(node.wait(now) != std::string("offline"));
  }
  CHECK_EQ(node.wait(later + 5 * kMinute), std::string("offline"));
}

TEST(a_bridge_that_restarts_knows_who_is_always_on) {
  Node node;
  Effects effects;
  Bridge bridge = rebooted(node.device, "awake", kNow, effects);
  CHECK_EQ(payload_on(effects, kReachable), kNothing);  // the broker has it
  CHECK(payload_on(effects, kHallTopic) != kNothing);
  CHECK_EQ(payload_on(bridge.tick(kNow + 5 * kMinute - 1), kReachable), kNothing);
  CHECK_EQ(payload_on(bridge.tick(kNow + 5 * kMinute), kReachable), std::string("offline"));

  // It can report before its next Hello
  Bridge again = rebooted(node.device, "awake", kNow, effects);
  const Effects reported = exchange(
      again, node.device, [&] { return node.device.report(Report{{{1, 1.0f}}}); }, kNow + 1000);
  CHECK(payload_on(reported, kState) != kNothing);
  CHECK_EQ(payload_on(reported, kReachable), kNothing);

  Bridge calm = rebooted(node.device, "online", kNow, effects);
  CHECK_EQ(payload_on(calm.tick(kNow + 500 * kMinute), kReachable), kNothing);
}

TEST(a_device_that_was_gone_stays_gone_after_a_restart_until_it_speaks) {
  Node node;
  Effects effects;
  Bridge bridge = rebooted(node.device, "offline", kNow, effects);
  CHECK_EQ(payload_on(effects, kReachable), kNothing);
  CHECK_EQ(payload_on(bridge.tick(kNow + 10 * kMinute), kReachable), kNothing);
  Device& device = node.device;
  Effects back = exchange(bridge, device, [&] { return device.hello(kAlwaysOn); },
                          kNow + 10 * kMinute);
  CHECK_EQ(payload_on(back, kReachable), std::string("awake"));
}

TEST(a_new_bridge_firmware_says_that_every_device_is_there) {
  // Home Assistant shows entities as unavailable until every topic has a message
  Node node;
  for (const char* retained : {static_cast<const char*>(nullptr), "", "what?"}) {
    Effects effects;
    rebooted(node.device, retained, kNow, effects);
    const std::vector<std::string> order = topics(effects);
    const auto there = std::find(order.begin(), order.end(), kReachable);
    CHECK(there < std::find(order.begin(), order.end(), kHallTopic));
    CHECK_EQ(payload_on(effects, kReachable), std::string("online"));
  }
}

TEST(nobody_else_tells_a_working_bridge_who_is_gone) {
  Node node;
  node.say(kAlwaysOn, kNow);
  node.bridge.on_mqtt_message(kReachable, "offline", kNow);
  CHECK_EQ(node.say(kAlwaysOn, kNow + kMinute), kNothing);
  CHECK_EQ(node.wait(kNow + 6 * kMinute), std::string("offline"));
}

TEST(a_bridge_is_silent_about_a_device_that_another_bridge_has) {
  Node node;
  node.say(kAlwaysOn, kNow);
  const Mac other = {0x34, 0x85, 0x18, 1, 2, 3};
  node.bridge.on_mqtt_message(owner_topic(node.device.mac),
                              owner_text({other, 100, 1234}), kNow);  // it paired there
  CHECK_EQ(node.wait(kNow + 60 * kMinute), kNothing);
  // It comes back, and the other one may have said anything
  CHECK_EQ(node.say(kAlwaysOn, kNow + 61 * kMinute), std::string("awake"));
}

TEST(a_bridge_says_it_again_when_another_one_wrote_over_it) {
  Node node;
  node.say(kAlwaysOn, kNow);
  const Effects again =
      node.bridge.on_mqtt_message(owner_topic(node.device.mac), "announce", kNow);
  CHECK_EQ(payload_on(again, kReachable), std::string("awake"));
}

TEST(forget_removes_what_the_bridge_said_about_the_device) {
  Node node;
  node.say(kAlwaysOn, kNow);
  const Effects forgotten =
      node.bridge.on_mqtt_message("espnow2mqtt/246f28a1b2c3/set/e2m_forget", "PRESS", kNow);
  CHECK_EQ(payload_on(forgotten, kReachable), std::string(""));
  CHECK_EQ(node.wait(kNow + 60 * kMinute), kNothing);
}
