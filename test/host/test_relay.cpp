// A device that is too far from the bridge, one or two relays, and a real Bridge.

#include <algorithm>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "bridge_rig.h"
#include "check.h"
#include "espnow2mqtt/device_driver.h"
#include "espnow2mqtt/ownership.h"
#include "espnow2mqtt/relay.h"

using namespace e2m;
using rig::kBridge;

namespace {

const Mac kFar = {0x24, 0x6f, 0x28, 0, 0, 1};
const Mac kPlug = {0x24, 0x6f, 0x28, 0, 0, 2};
const Mac kLamp = {0x24, 0x6f, 0x28, 0, 0, 3};
constexpr uint64_t kNow = 1000;
constexpr int8_t kRssi = -61;  // between two devices

Bytes frame(PacketType type, const Mac& origin, uint8_t ttl = kTtl, uint32_t counter = 1) {
  return *seal(Key{{1}}, Header{type, origin, Seq{1, counter}, 1, 0, ttl}, Bytes{1, 2, 3});
}

std::optional<Frame> up(Relay& relay, const Bytes& bytes, bool direct = true, uint64_t now = kNow) {
  return relay.pass_on(bytes, kFar, kPlug, kBridge, direct, now);
}

// Devices on a line, where each hears only its neighbours. Place 0 is the bridge.
struct Line {
  struct Node {
    DeviceConfig config;
    DeviceFlash flash;
    std::optional<DeviceSession> session;
    std::vector<ReportItem> commands;
    std::vector<Notice> notices;
  };
  struct Air {
    size_t from;
    Frame frame;
  };

  uint64_t now = 0;
  Bridge bridge{kBridge, 1, 0};
  std::vector<Node> nodes;  // node i is at place i + 1
  std::deque<Air> air;
  std::vector<Publish> published;
  std::vector<Air> sent;
  size_t reach = 1;
  size_t far_reach = 2;             // in Long Range mode
  bool bridge_hears_far = false;
  std::vector<size_t> off;           // places without power
  std::optional<size_t> deaf_to;     // the bridge misses broadcasts from here

  // Those in long_range have that mode
  Line(const std::vector<Mac>& macs, const std::vector<bool>& relays,
       const std::vector<bool>& long_range = {}) {
    keep(rig::connect(bridge, now = 10000));
    for (size_t i = 0; i < macs.size(); ++i) {
      Node& node = nodes.emplace_back();
      node.config.mac = macs[i];
      node.config.listening = relays[i];
      node.config.relay = relays[i];
      node.config.long_range = i < long_range.size() && long_range[i];
      node.config.description.name = "Node " + std::to_string(i + 1);
      node.config.description.entities = {
          rig::make_entity(1, EntityKind::Sensor, "value", "Value"),
          rig::make_entity(2, EntityKind::Switch, "power", "Power")};
      node.flash.key = Key{{static_cast<uint8_t>(i + 1)}};
      node.flash.bridge = kBridge;
      node.flash.paired = 1;
      node.flash.channel = 6;
      bridge.restore({node.config.mac, {node.flash.key, {}}});
      node.session.emplace(*DeviceSession::boot(node.config, node.flash));
    }
  }

  static size_t distance(size_t a, size_t b) { return a > b ? a - b : b - a; }
  Mac mac_at(size_t place) const { return place == 0 ? kBridge : nodes[place - 1].config.mac; }

  void put(size_t from, const Frame& frame) {
    sent.push_back({from, frame});
    air.push_back({from, frame});
  }

  void keep(Effects effects) {
    for (Publish& p : effects.publish) published.push_back(std::move(p));
    for (const Frame& frame : effects.send) put(0, frame);
  }

  void keep(size_t place, DeviceEffects effects) {
    Node& node = nodes[place - 1];
    if (effects.save) node.flash = *effects.save;
    for (ReportItem& command : effects.commands) node.commands.push_back(std::move(command));
    if (effects.notice) node.notices.push_back(*effects.notice);
    if (effects.pass_on) put(place, *effects.pass_on);
    if (effects.send) put(place, *effects.send);
  }

  void deliver(const Air& a) {
    for (size_t place = 0; place <= nodes.size(); ++place) {
      if (place == a.from) continue;
      if (distance(place, a.from) > (a.frame.long_range ? far_reach : reach)) continue;
      const bool hears_far = place == 0 ? bridge_hears_far : nodes[place - 1].config.long_range;
      if (a.frame.long_range && !hears_far) continue;
      if (std::count(off.begin(), off.end(), place) > 0) continue;
      if (place == 0 && deaf_to == a.from && a.frame.to == kBroadcast) continue;
      if (a.frame.to != kBroadcast && a.frame.to != mac_at(place)) continue;
      if (place == 0) {
        keep(bridge.receive(a.frame.bytes, RadioInfo{mac_at(a.from), -50}, now));
      } else {
        keep(place, nodes[place - 1].session->receive(a.frame.bytes, mac_at(a.from), now, kRssi));
      }
    }
  }

  void run(uint32_t ms) {
    for (uint32_t i = 0; i < ms; ++i) {
      ++now;
      for (size_t left = air.size(); left > 0; --left) {  // one hop takes 1 ms
        const Air a = std::move(air.front());
        air.pop_front();
        deliver(a);
      }
      for (size_t i = 0; i < nodes.size(); ++i) keep(i + 1, nodes[i].session->tick(now));
      if (now % 10 == 0) keep(bridge.tick(now));
    }
  }

  std::string last_on(const std::string& topic) const {
    std::string payload = "(nothing)";
    for (const Publish& p : published) {
      if (p.topic == topic) payload = p.payload;
    }
    return payload;
  }
  std::string value_of(size_t place) const {
    return last_on("espnow2mqtt/" + mac_text(mac_at(place)) + "/state/value");
  }
};

}  // namespace

TEST(relay_hands_a_packet_to_the_bridge_and_its_answer_to_everyone) {
  Relay relay;
  const Bytes report = frame(PacketType::Report, kFar);
  std::optional<Frame> passed = up(relay, report);
  REQUIRE(passed.has_value());
  CHECK(passed->to == kBridge);
  Bytes expected = report;
  set_ttl(expected, 1);
  CHECK_EQ(passed->bytes, expected);
  CHECK(open(Key{{1}}, passed->bytes).ok());

  passed = relay.pass_on(frame(PacketType::Ack, kBridge), kBridge, kPlug, kBridge, true, kNow);
  REQUIRE(passed.has_value());
  CHECK(passed->to == kBroadcast);
}

TEST(relay_out_of_the_bridges_range_uses_other_relays) {
  Relay relay;
  CHECK(up(relay, frame(PacketType::Report, kFar), false)->to == kBroadcast);
  const Bytes answer = frame(PacketType::Ack, kBridge, 1);
  CHECK(relay.pass_on(answer, kLamp, kPlug, kBridge, false, kNow).has_value());
  // One in the bridge's range gets answers from the bridge itself
  CHECK(!Relay().pass_on(answer, kLamp, kPlug, kBridge, true, kNow).has_value());
}

TEST(relay_lets_no_frame_circle) {
  Relay relay;
  CHECK(!up(relay, frame(PacketType::Report, kFar, 0)).has_value());
  CHECK(!up(relay, frame(PacketType::Report, kPlug)).has_value());  // its own
  // Anybody can write a high ttl
  const std::optional<Frame> passed = up(relay, frame(PacketType::Report, kFar, 15));
  const Header header = *peek_header(passed->bytes);
  CHECK_EQ(header.ttl, 1);

  Bytes report = frame(PacketType::Report, kFar, kTtl, 2);
  CHECK(up(relay, report).has_value());
  set_ttl(report, 1);
  CHECK(!up(relay, report, true, kNow + 49).has_value());
  // The device sends it again when an answer got lost
  set_tries(report, 3);
  CHECK(up(relay, report, true, kNow + 49).has_value());
  CHECK(up(relay, report, true, kNow + 49 + 50).has_value());
}

// Of a firmware, straight to the device that asked, so that its radio confirms it
TEST(relay_hands_a_block_to_the_device_that_asked) {
  const auto block = [](size_t size, Rate rate) {
    const Header header{PacketType::Block, kBridge, Seq{1, 1}, 1, 0, kTtl};
    Bytes sealed = *seal(Key{{1}}, header, Bytes(size - kHeaderSize - kTagSize));
    set_relay_rate(sealed, rate);
    return sealed;
  };
  Relay relay;
  CHECK(up(relay, frame(PacketType::Fetch, kFar)).has_value());
  const std::optional<Frame> passed =
      relay.pass_on(block(kMaxLongFrame, Rate::Mbit11), kBridge, kPlug, kBridge, true, kNow + 5);
  REQUIRE(passed.has_value());
  CHECK(passed->to == kFar);
  CHECK(passed->rate == Rate::Mbit11);
  CHECK(open(Key{{1}}, passed->bytes).ok());
  const Bytes short_one = block(kMaxFrame, Rate::Mbit1);
  CHECK(relay.pass_on(short_one, kBridge, kPlug, kBridge, true, kNow + 6)->rate == Rate::Mbit1);

  // The device may be near another relay by now
  const uint64_t later = kNow + 1000;
  CHECK(relay.pass_on(short_one, kBridge, kPlug, kBridge, true, later)->to == kBroadcast);
  const Bytes ack = frame(PacketType::Ack, kBridge);
  CHECK(relay.pass_on(ack, kBridge, kPlug, kBridge, true, kNow + 7)->to == kBroadcast);
}

// It can't check a Fetch, so a wrong one must not take the data away from the device
TEST(relay_follows_no_fetch_that_can_be_a_wrong_one) {
  const Mac other{1, 2, 3, 4, 5, 6};
  const auto fetch = [](const Mac& origin, uint32_t counter, Seq seen = Seq{1, 1}, uint16_t hash = 0) {
    const Header header{PacketType::Fetch, origin, Seq{seen.epoch, counter}, seen.counter, hash, kTtl};
    return *seal(Key{{1}}, header, Bytes{1});
  };
  const Bytes block = frame(PacketType::Block, kBridge);
  // Where the data goes after a Fetch of the device from its own radio, and this one
  const auto goes_to = [&](const Bytes& wrong, const Mac& from, const Mac& first = kFar) {
    Relay relay;
    CHECK(relay.pass_on(fetch(kFar, 1), first, kPlug, kBridge, true, kNow).has_value());
    relay.pass_on(wrong, from, kPlug, kBridge, true, kNow + 1);
    return relay.pass_on(block, kBridge, kPlug, kBridge, true, kNow + 2)->to;
  };
  CHECK(goes_to(fetch(kFar, 1), other) == kFar);
  CHECK(goes_to(fetch(kFar, 2), other) == kBroadcast);  // both can hear this
  CHECK(goes_to(fetch(kFar, 2), kFar) == kFar);
  // Of another home, with another epoch or description
  CHECK(goes_to(fetch(other, 2, Seq{2, 1}), other) == kFar);
  CHECK(goes_to(fetch(other, 2, Seq{1, 2}), other) == kFar);
  CHECK(goes_to(fetch(other, 2, Seq{1, 1}, 7), other) == kFar);
  // If it can be either, both hear it
  CHECK(goes_to(fetch(other, 2), other) == kBroadcast);
  CHECK(goes_to(fetch(kFar, 2), other, kLamp) == kBroadcast);
  CHECK(goes_to(fetch(kFar, 2), kLamp, kLamp) == kLamp);
  CHECK(goes_to(fetch(kFar, 2), kFar, kLamp) == kFar);
}

// It hears the device now and then, but the device never hears it
TEST(relay_leaves_a_device_to_another_one_that_reaches_it) {
  const auto fetch = [](uint32_t counter, uint8_t tries) {
    Bytes sealed = *seal(Key{{1}}, Header{PacketType::Fetch, kFar, Seq{1, counter}, 1, 0, kTtl}, Bytes{1});
    set_tries(sealed, tries);
    return sealed;
  };
  Relay relay;
  uint64_t now = kNow;
  uint32_t blocks = 0;
  const auto goes_to = [&](size_t size) {
    const Header header{PacketType::Block, kBridge, Seq{1, ++blocks}, 1, 0, kTtl};
    const Bytes block = *seal(Key{{1}}, header, Bytes(size - kHeaderSize - kTagSize));
    return relay.pass_on(block, kBridge, kPlug, kBridge, true, now + 5)->to;
  };
  const auto hear = [&](uint32_t counter, uint8_t tries, bool also_other) {
    now += 60;
    relay.pass_on(fetch(counter, tries), kFar, kPlug, kBridge, true, now);
    if (also_other) relay.pass_on(fetch(counter, tries), kLamp, kPlug, kBridge, true, now + 2);
  };
  hear(1, 0, true);
  CHECK(goes_to(kMaxFrame) == kFar);
  hear(1, 1, true);  // so it got lost
  CHECK(goes_to(kMaxFrame) == kBroadcast);
  CHECK(goes_to(kMaxLongFrame) == kFar);  // the other one can't pass it on
  // It tries again later, and less often each time
  int direct = 0;
  for (uint32_t counter = 2; counter < 202; ++counter) {
    hear(counter, 0, true);
    if (goes_to(kMaxFrame) != kFar) continue;
    ++direct;
    hear(counter, 1, true);
    CHECK(goes_to(kMaxFrame) == kBroadcast);
  }
  CHECK(direct >= 2);
  CHECK(direct <= 8);
  // Without another relay, it's the only way
  now += 1000;
  hear(300, 0, false);
  CHECK(goes_to(kMaxFrame) == kFar);
  hear(300, 1, false);
  CHECK(goes_to(kMaxFrame) == kFar);
}

// An ESP8266 or an older version behind it could not take it
TEST(relay_broadcasts_no_long_frame) {
  Relay relay;
  const auto block = [](size_t size) {
    const Header header{PacketType::Block, kBridge, Seq{1, 1}, 1, 0, kTtl};
    return *seal(Key{{1}}, header, Bytes(size - kHeaderSize - kTagSize));
  };
  CHECK(!relay.pass_on(block(kMaxFrame + 1), kBridge, kPlug, kBridge, true, kNow).has_value());
  CHECK(relay.pass_on(block(kMaxFrame), kBridge, kPlug, kBridge, true, kNow).has_value());
}

TEST(relay_never_passes_on_a_pairing) {
  Relay relay;
  for (PacketType type : {PacketType::PairReq, PacketType::PairResp, PacketType::CodePairReq,
                          PacketType::CodePairResp}) {
    const Bytes plain = *frame_plain(Header{type, kFar, Seq{1, 1}, 0, 0, kTtl}, Bytes(72));
    CHECK(!up(relay, plain).has_value());
    CHECK(!relay.pass_on(plain, kBridge, kPlug, kBridge, true, kNow).has_value());
  }
  CHECK(!up(relay, Bytes{1, 2, 3}).has_value());
}

TEST(a_far_device_works_through_one_and_two_relays) {
  for (size_t far : {2, 3}) {
    std::vector<Mac> macs = {kPlug, kLamp, kFar};
    if (far == 2) macs = {kPlug, kFar};
    std::vector<bool> relays(far, true);
    relays.back() = false;
    Line line(macs, relays);
    DeviceSession& session = *line.nodes[far - 1].session;
    CHECK(session.set_value(1, 21).ok());
    line.run(5000);
    CHECK_EQ(line.value_of(far), std::string("21"));
    CHECK(session.idle());
    CHECK(line.nodes[far - 1].notices.empty());

    // Now it knows that it needs a relay, and loses no time with the bridge's address
    line.sent.clear();
    CHECK(session.set_value(1, 22).ok());
    line.run(12);
    CHECK_EQ(line.value_of(far), std::string("22"));
    CHECK(session.idle());
    CHECK_EQ(line.sent.size(), 2 * far);

    // It also remembers that in deep sleep
    DeviceRtc rtc = session.sleep();
    session = *DeviceSession::wake(line.nodes[far - 1].config, rtc);
    CHECK(session.set_value(1, 23).ok());
    line.run(12);
    CHECK_EQ(line.value_of(far), std::string("23"));

    // Commands come the same way
    line.keep(line.bridge.on_mqtt_message(command_topic(kFar, "power"), "ON", line.now));
    session.poll();
    line.run(200);
    CHECK(line.nodes[far - 1].commands == (std::vector<ReportItem>{{2, true}}));

    // Home Assistant sees which relay the bridge hears, and how well that one hears the device
    line.run(60000);
    CHECK(session.set_value(1, 24).ok());
    line.run(200);
    const std::string topic = "espnow2mqtt/" + mac_text(kFar) + "/diagnostics";
    const std::string signal =
        far == 2 ? R"(,"relay_rssi":-61)"
                 : ",\"first_relay\":\"" + mac_text(kLamp) + "\",\"first_relay_rssi\":-61";
    CHECK_EQ(line.last_on(topic), R"({"rssi":-50,"loss":null,"route":"Node 1","relay":")" +
                                      mac_text(line.mac_at(1)) + R"(","relays":)" +
                                      std::to_string(far - 1) + signal + "}");
  }
}

namespace {

// Sends a new value, and returns the address that each try went to.
std::vector<Mac> tries_of_a_report(Line& line, size_t place, float value) {
  line.sent.clear();
  CHECK(line.nodes[place - 1].session->set_value(1, value).ok());
  line.run(200);
  CHECK(line.nodes[place - 1].session->idle());
  std::vector<Mac> tries;
  for (const Line::Air& a : line.sent) {
    if (a.from == place) tries.push_back(a.frame.to);
  }
  return tries;
}

}  // namespace

TEST(a_device_with_a_weak_signal_stays_with_both_ways) {
  const std::vector<Mac> both = {kBroadcast}, direct = {kBridge};
  Line line({kPlug, kFar}, {true, false});
  CHECK(line.nodes[1].session->set_value(1, 1).ok());
  line.run(5000);
  CHECK(tries_of_a_report(line, 2, 2) == both);

  // Now the bridge hears it, too, and its own answer is the first one. That can be luck.
  line.reach = 2;
  for (int i = 0; i < 7; ++i) CHECK(tries_of_a_report(line, 2, 10 + i) == both);
  // It was, so the count starts again, also over a deep sleep
  line.deaf_to = 2;
  CHECK(tries_of_a_report(line, 2, 20) == both);
  line.deaf_to.reset();
  for (int i = 0; i < 8; ++i) {
    DeviceSession& session = *line.nodes[1].session;
    DeviceRtc rtc = session.sleep();
    session = *DeviceSession::wake(line.nodes[1].config, rtc);
    CHECK(tries_of_a_report(line, 2, 30 + i) == both);
  }
  // So many in a row are no luck
  for (int i = 0; i < 3; ++i) CHECK(tries_of_a_report(line, 2, 40 + i) == direct);
}

TEST(a_device_goes_back_to_the_bridge_when_its_relay_is_off) {
  Line line({kPlug, kFar}, {true, false});
  CHECK(line.nodes[1].session->set_value(1, 1).ok());
  line.run(5000);
  line.reach = 2;
  line.off = {1};
  line.deaf_to = 2;
  CHECK(tries_of_a_report(line, 2, 2) == (std::vector<Mac>{kBroadcast, kBridge}));
  CHECK_EQ(line.value_of(2), std::string("2"));
  CHECK(tries_of_a_report(line, 2, 3) == std::vector<Mac>{kBridge});
}

namespace {

const std::string kConnections = BridgeId{kBridge}.topic(kConnectionsPart);

void choose(Line& line, const std::string& connections) {
  line.keep(line.bridge.on_mqtt_message(kConnections, connections, line.now));
}

std::string way_of(const Line& line, const Mac& mac) {
  return line.last_on("espnow2mqtt/" + mac_text(mac) + "/diagnostics");
}

bool uses(const Line& line, const Mac& mac, const Mac& relay) {
  return way_of(line, mac).find("\"relay\":\"" + mac_text(relay)) != std::string::npos;
}

}  // namespace

// An ESP8266 can't pass on long frames, so nothing else says it
TEST(a_relay_says_that_it_is_one_before_a_device_needs_it) {
  Line line({kPlug, kFar}, {true, true});
  line.nodes[1].config.relay = false;
  for (Line::Node& node : line.nodes) {
    node.config.start = StartReason::Power;
    node.session.emplace(*DeviceSession::boot(node.config, node.flash));
  }
  line.reach = 2;
  line.run(5000);
  CHECK(way_of(line, kPlug).find(R"("is_relay":true)") != std::string::npos);
  CHECK(way_of(line, kFar).find("is_relay") == std::string::npos);
  CHECK(way_of(line, kFar).find(R"("route":"Bridge")") != std::string::npos);
}

TEST(a_device_uses_the_relay_that_somebody_chose) {
  Line line({kPlug, kLamp, kFar}, {true, true, false});
  line.reach = 3;  // it needs none
  const std::vector<Mac> broadcast = {kBroadcast}, direct = {kBridge};
  for (int i = 0; i < 10; ++i) tries_of_a_report(line, 3, i);
  CHECK(tries_of_a_report(line, 3, 10) == direct);

  for (const Mac& relay : {kPlug, kLamp}) {
    choose(line, mac_text(kFar) + "=" + mac_text(relay));
    tries_of_a_report(line, 3, 20);
    for (int i = 0; i < 12; ++i) {
      line.run(6000);
      CHECK(tries_of_a_report(line, 3, 30 + i) == broadcast);
      CHECK_EQ(line.value_of(3), std::to_string(30 + i));
    }
    CHECK(uses(line, kFar, relay));
    CHECK(way_of(line, kFar).find("choice_failed") == std::string::npos);
  }

  CHECK(way_of(line, kPlug).find(R"("is_relay":true)") != std::string::npos);
  CHECK(way_of(line, kFar).find("is_relay") == std::string::npos);

  // Without a choice, it takes the shortest way again
  choose(line, "");
  for (int i = 0; i < 8; ++i) CHECK(tries_of_a_report(line, 3, 50 + i) == broadcast);
  line.run(61 * 1000);
  CHECK(tries_of_a_report(line, 3, 60) == direct);
  CHECK(way_of(line, kFar).find("relay\"") == std::string::npos);
}

TEST(a_device_uses_the_direct_way_that_somebody_chose) {
  Line line({kPlug, kFar}, {true, false});
  CHECK(line.nodes[1].session->set_value(1, 1).ok());
  line.run(5000);
  line.reach = 2;
  choose(line, mac_text(kFar) + "=direct");
  for (int i = 0; i < 8; ++i) tries_of_a_report(line, 2, 10 + i);
  // The bridge misses broadcasts, so the relay would keep the device otherwise
  line.deaf_to = 2;
  for (int i = 0; i < 9; ++i) {
    CHECK(tries_of_a_report(line, 2, 20 + i) == std::vector<Mac>{kBridge});
  }
  line.run(61 * 1000);
  tries_of_a_report(line, 2, 30);
  CHECK(way_of(line, kFar).find("relay\"") == std::string::npos);
}

TEST(a_choice_that_does_not_work_costs_no_packet) {
  Line line({kPlug, kLamp, kFar}, {true, true, false});
  line.reach = 3;
  choose(line, mac_text(kFar) + "=" + mac_text(kPlug));
  for (int i = 0; i < 4; ++i) tries_of_a_report(line, 3, i);
  line.off = {1};
  const auto tries = [&](int value) {
    const size_t sent = tries_of_a_report(line, 3, value).size();
    CHECK_EQ(line.value_of(3), std::to_string(value));
    return sent;
  };
  CHECK_EQ(tries(10), 3u);
  CHECK_EQ(tries(11), 3u);
  // Now it is free for a while, and says so
  for (int i = 0; i < 10; ++i) CHECK_EQ(tries(20 + i), 1u);
  line.run(61 * 1000);
  CHECK_EQ(tries(30), 1u);
  CHECK(way_of(line, kFar).find(R"("choice_failed":true)") != std::string::npos);

  // It tries again after 10 minutes, and then after 20
  line.run(10 * 60 * 1000);
  CHECK_EQ(tries(40), 3u);
  CHECK_EQ(tries(41), 1u);
  line.run(11 * 60 * 1000);
  CHECK_EQ(tries(42), 1u);
  line.run(10 * 60 * 1000);
  line.off = {};
  tries(50);
  for (int i = 0; i < 5; ++i) CHECK_EQ(tries(51 + i), 1u);
  line.run(61 * 1000);
  CHECK_EQ(tries(60), 1u);
  CHECK(uses(line, kFar, kPlug));
  CHECK(way_of(line, kFar).find("choice_failed") == std::string::npos);
}

// Its answers come through the relay, and so must what wakes it
TEST(a_nudge_takes_the_way_that_somebody_chose) {
  Line line({kPlug, kLamp}, {true, true});
  line.reach = 2;
  choose(line, mac_text(kLamp) + "=" + mac_text(kPlug));
  tries_of_a_report(line, 2, 1);
  tries_of_a_report(line, 2, 2);
  line.run(2000);  // a device says at most one Hello in a second
  line.sent.clear();
  line.keep(line.bridge.on_mqtt_message(command_topic(kLamp, "power"), "ON", line.now));
  REQUIRE(!line.sent.empty());
  CHECK(line.sent[0].frame.to == kPlug);
  line.run(300);
  CHECK(line.nodes[1].commands == (std::vector<ReportItem>{{2, true}}));
}

TEST(a_relay_that_is_forgotten_is_no_choice) {
  Line line({kPlug, kLamp, kFar}, {true, true, false});
  line.reach = 3;
  for (int i = 0; i < 10; ++i) tries_of_a_report(line, 3, i);
  choose(line, mac_text(kFar) + "=" + mac_text(kPlug));
  line.keep(line.bridge.on_mqtt_message(command_topic(kPlug, kForgetKey), "PRESS",
                                        line.now));
  line.off = {1};
  CHECK_EQ(tries_of_a_report(line, 3, 20).size(), 1u);
}

// Two relays that should go through each other reach the bridge anyway
TEST(choices_in_a_circle_do_no_harm) {
  Line line({kPlug, kLamp}, {true, true});
  line.reach = 2;
  choose(line, mac_text(kLamp) + "=" + mac_text(kPlug) + " " + mac_text(kPlug) + "=" +
                   mac_text(kLamp));
  for (int i = 0; i < 40; ++i) {
    for (size_t place : {1, 2}) {
      tries_of_a_report(line, place, i);
      CHECK_EQ(line.value_of(place), std::to_string(i));
    }
  }
}

// Somebody looks for a good place, and compares the ways there. Home Assistant says it again and
// again. Returns the readings of that time.
namespace {

std::vector<std::string> try_way(Line& line, const Mac& mac, const std::string& way, int seconds) {
  const std::string topic = "espnow2mqtt/" + mac_text(mac) + "/place";
  std::vector<std::string> readings;
  for (int i = 0; i < seconds; ++i) {
    if (i % 5 == 0) {
      const std::string order = way.empty() ? "ON" : "ON " + way;
      line.keep(line.bridge.on_mqtt_message(command_topic(mac, kPlaceKey), order, line.now));
    }
    line.published.clear();
    line.run(1000);
    for (const Publish& p : line.published) {
      const bool is_reading = p.payload.find(R"("diagnostics":null)") == std::string::npos;
      if (p.topic == topic && is_reading) readings.push_back(p.payload);
    }
  }
  return readings;
}

bool all_have(const std::vector<std::string>& texts, const std::string& part) {
  return std::all_of(texts.begin(), texts.end(), [&](const std::string& text) {
    return text.find(part) != std::string::npos;
  });
}

}  // namespace

TEST(somebody_can_try_each_way_and_the_choice_of_the_device_stays) {
  Line line({kPlug, kLamp, kFar}, {true, true, true});
  line.reach = 3;
  choose(line, mac_text(kFar) + "=" + mac_text(kPlug));
  const std::string plug = R"("relay":")" + mac_text(kPlug) + '"';
  const std::string lamp = R"("relay":")" + mac_text(kLamp) + '"';
  try_way(line, kFar, "", 5);

  // As it was chosen, and one reading for each packet
  std::vector<std::string> readings = try_way(line, kFar, "", 10);
  CHECK(readings.size() >= 18 && readings.size() <= 22);
  CHECK(all_have(readings, plug));
  CHECK(all_have(readings, R"("way":null)"));

  readings = try_way(line, kFar, mac_text(kLamp), 10);
  CHECK(readings.size() >= 18 && readings.size() <= 22);
  CHECK(all_have(readings, lamp));
  CHECK(all_have(readings, R"("way":")" + mac_text(kLamp) + '"'));
  CHECK(readings.back().find(R"("asked":10,"answers":10)") != std::string::npos);
  CHECK(readings.back().find(R"("relay_rssi":-61)") != std::string::npos);

  readings = try_way(line, kFar, "direct", 10);
  CHECK(readings.size() >= 18);
  for (const std::string& text : readings) CHECK(text.find("\"relay\"") == std::string::npos);
  CHECK(all_have(readings, R"("way":"direct")"));
  CHECK(try_way(line, kFar, "auto", 10).size() >= 18);

  // Nobody looks any more
  line.run(25 * 1000);
  for (int i = 0; i < 4; ++i) tries_of_a_report(line, 3, i);
  line.run(61 * 1000);
  tries_of_a_report(line, 3, 10);
  CHECK(uses(line, kFar, kPlug));
}

TEST(a_way_that_somebody_tries_shows_nothing_if_it_does_not_reach_the_device) {
  Line line({kPlug, kLamp, kFar}, {true, true, true});
  line.reach = 3;
  try_way(line, kFar, mac_text(kPlug), 5);
  line.off = {1};
  CHECK(try_way(line, kFar, mac_text(kPlug), 10).empty());
  // Its values still arrive, and also after a time in which others would give up
  for (int i = 0; i < 10; ++i) {
    CHECK(line.nodes[2].session->set_value(1, i).ok());
    CHECK(try_way(line, kFar, mac_text(kPlug), 1).empty());
    CHECK_EQ(line.value_of(3), std::to_string(i));
  }
  // It works again at the next place
  line.off = {};
  CHECK(try_way(line, kFar, mac_text(kPlug), 10).size() >= 16);

  // The relay is gone, and any other way will do
  line.off = {1};
  CHECK(try_way(line, kFar, "auto", 10).size() >= 14);

  for (const char* wrong : {"ON plug", "ON 246f28000009", "ON direct ", "QUICK", "SLOW  auto"}) {
    CHECK(line.bridge.on_mqtt_message(command_topic(kFar, kPlaceKey), wrong, line.now).refused ==
          Error::BadValue);
  }
}

TEST(a_choice_that_was_removed_while_the_bridge_was_away_is_over) {
  Line line({kPlug, kFar}, {true, false});
  line.reach = 2;  // it needs no relay
  const std::string through_plug = mac_text(kFar) + "=" + mac_text(kPlug);
  choose(line, through_plug);
  const auto reconnect = [&line](const std::string& kept_by_broker) {
    line.bridge.on_mqtt_disconnected();
    line.keep(rig::connect(line.bridge, line.now));
    if (!kept_by_broker.empty()) choose(line, kept_by_broker);
    line.run(5000);
    for (int i = 0; i < 9; ++i) tries_of_a_report(line, 2, i);
    line.run(61 * 1000);
    tries_of_a_report(line, 2, 10);
  };
  reconnect(through_plug);
  CHECK(uses(line, kFar, kPlug));
  reconnect("");  // the broker sends nothing then
  CHECK(!uses(line, kFar, kPlug));
}

TEST(connections_skip_what_they_can_not_read) {
  const std::string far = mac_text(kFar), plug = mac_text(kPlug);
  using Connections = std::vector<std::pair<Mac, Mac>>;
  CHECK(parse_connections(far + "=" + plug + " " + plug + "=direct") ==
        (Connections{{kFar, kPlug}, {kPlug, kPlug}}));
  for (const std::string& bad : std::vector<std::string>{"", " ", far, far + "=", "=" + plug,
                                 far + "=near", "x=direct", far + "=" + plug + "0"}) {
    CHECK(parse_connections(bad).empty());
    CHECK(parse_connections(bad + " " + far + "=direct") == (Connections{{kFar, kFar}}));
  }
}

TEST(the_signal_of_a_device_stays_when_two_relays_hear_it) {
  Line line({kPlug, kLamp, kFar}, {true, true, false});
  line.reach = 2;
  CHECK(line.nodes[2].session->set_value(1, 1).ok());
  line.run(130 * 1000);  // each relay has said it by now
  for (int i = 0; i < 12; ++i) {
    CHECK(line.nodes[2].session->set_value(1, 10 + i).ok());
    line.run(11 * 1000);
    const std::string way = line.last_on("espnow2mqtt/" + mac_text(kFar) + "/diagnostics");
    CHECK(way.find(R"("relays":1,"relay_rssi":-61})") != std::string::npos);
  }
}

TEST(the_name_of_the_first_relay_is_not_an_old_one) {
  Line line({kPlug, kLamp, kFar}, {true, true, false});
  DeviceSession& session = *line.nodes[2].session;
  const auto names_it = [&](float value, uint32_t after_ms) {
    line.run(after_ms);
    CHECK(session.set_value(1, value).ok());
    line.run(1000);
    const std::string way = line.last_on("espnow2mqtt/" + mac_text(kFar) + "/diagnostics");
    CHECK(way.find("\"relays\":2") != std::string::npos);
    return way.find("\"first_relay\":\"" + mac_text(kLamp)) != std::string::npos;
  };
  CHECK(!names_it(1, 2000));  // the last relay hasn't said it yet
  CHECK(names_it(2, 60 * 1000));
  CHECK(!names_it(3, 4 * 60 * 1000));
  CHECK(names_it(4, 60 * 1000));
}

TEST(a_nudge_reaches_a_listening_device_through_a_relay) {
  Line line({kPlug, kLamp}, {true, true});
  line.run(5000);
  line.keep(line.bridge.on_mqtt_message(command_topic(kLamp, "power"), "ON", line.now));
  line.run(100);
  CHECK(line.nodes[1].commands == (std::vector<ReportItem>{{2, true}}));
}

TEST(relay_notes_only_the_signals_of_devices_that_it_hears_itself) {
  Relay relay;
  const auto hear = [&](PacketType type, const Mac& origin, const Mac& from, int8_t rssi) {
    relay.hear(*peek_header(frame(type, origin)), from, rssi);
  };
  hear(PacketType::Report, kFar, kLamp, -40);
  hear(PacketType::Ack, kBridge, kBridge, -40);
  hear(PacketType::Report, kFar, kFar, -70);
  hear(PacketType::Report, kLamp, kLamp, -50);
  hear(PacketType::Hello, kFar, kFar, -72);
  CHECK(relay.take_signals(1) == (std::vector<HeardDevice>{{kLamp, -50}}));
  CHECK(relay.take_signals(9) == (std::vector<HeardDevice>{{kFar, -72}}));
  CHECK(relay.take_signals(9).empty());

  for (uint8_t i = 0; i < 40; ++i) {
    const Mac mac = {0x24, 0x6f, 0x28, 0, 1, i};
    hear(PacketType::Report, mac, mac, -70);
  }
  const std::vector<HeardDevice> kept = relay.take_signals(100);
  CHECK_EQ(kept.size(), size_t{32});
  CHECK_EQ(kept.front().device[5], 8);
}

TEST(relay_notes_the_relay_before_it) {
  Relay relay;
  const auto pass = [&](const Mac& origin, const Mac& from, uint8_t ttl, uint32_t counter) {
    return relay.pass_on(frame(PacketType::Report, origin, ttl, counter), from, kPlug, kBridge, true, kNow);
  };
  CHECK(pass(kFar, kFar, 2, 1).has_value());
  CHECK(relay.take_first_relays(9).empty());

  const Mac other = {0x24, 0x6f, 0x28, 0, 0, 9};
  CHECK(pass(kFar, kLamp, 1, 2).has_value());
  CHECK(!pass(kFar, other, 1, 2).has_value());  // the same packet, but the bridge gets the first copy
  CHECK(!pass(kFar, other, 0, 3).has_value());
  CHECK(relay.take_first_relays(9) == (std::vector<FirstRelay>{{kFar, kLamp}}));
  CHECK(relay.take_first_relays(9).empty());

  CHECK(pass(kFar, kLamp, 1, 4).has_value());
  CHECK(pass(other, kLamp, 1, 1).has_value());
  CHECK(pass(kFar, other, 1, 5).has_value());
  CHECK(relay.take_first_relays(1) == (std::vector<FirstRelay>{{other, kLamp}}));
  CHECK(relay.take_first_relays(9) == (std::vector<FirstRelay>{{kFar, other}}));
}

TEST(a_relay_sends_signals_only_to_a_bridge_that_wants_them) {
  DeviceConfig config;
  config.mac = kPlug;
  config.listening = config.relay = true;
  config.description.entities = {rig::make_entity(1, EntityKind::Sensor, "value", "Value")};
  DeviceFlash flash;
  flash.key = Key{{1}};
  flash.bridge = kBridge;
  flash.paired = 1;
  flash.channel = 6;
  DeviceSession session = *DeviceSession::boot(config, flash);
  uint64_t now = 0;
  uint32_t counter = 0;
  DeviceEffects last;
  while (!last.send) last = session.tick(++now);

  std::vector<FirstRelay> first_relays;
  // What it sends after an answer to its last packet
  const auto answer = [&](bool wants, bool resync, bool extras = false) {
    const Header asked = open(flash.key, last.send->bytes)->header;
    Ack ack;
    ack.in_reply_to = asked.seq.counter;
    ack.wants_signals = wants;
    ack.takes_extras = extras;
    ack.resync = resync;
    const Header header{PacketType::Ack, kBridge, Seq{1, ++counter}, asked.seq.epoch, 0, 0};
    last = session.receive(*seal(flash.key, header, encode(ack)), kBridge, now);
    const Bytes far = *seal(Key{{9}}, Header{PacketType::Report, kFar, Seq{1, counter}, 1, 0, 2},
                            Bytes{1, 2, 3});
    const Bytes farther = *seal(Key{{8}}, Header{PacketType::Report, kLamp, Seq{1, counter}, 1, 0, 1},
                                Bytes{1, 2, 3});
    if (!last.send) {
      session.receive(far, kFar, now, kRssi);
      session.receive(farther, kFar, now, kRssi);
    }
    while (!last.send) last = session.tick(++now);
    const Hello hello = *decode_hello(open(flash.key, last.send->bytes)->payload);
    first_relays = hello.first_relays;
    return hello.signals;
  };
  const std::vector<HeardDevice> heard = {{kFar, kRssi}};
  CHECK(answer(false, false).empty());
  CHECK(first_relays.empty());
  CHECK(answer(true, false) == heard);
  CHECK(first_relays.empty());
  CHECK(answer(true, false, true) == heard);
  CHECK(first_relays == (std::vector<FirstRelay>{{kLamp, kFar}}));
  CHECK(answer(false, true).empty());  // an older bridge has taken over
}

TEST(without_a_relay_a_far_device_reaches_nobody) {
  Line line({kPlug, kFar}, {false, false});
  line.nodes[0].config.listening = true;
  line.nodes[0].session.emplace(*DeviceSession::boot(line.nodes[0].config, line.nodes[0].flash));
  CHECK(line.nodes[1].session->set_value(1, 21).ok());
  line.run(5000);
  CHECK_EQ(line.value_of(2), std::string("(nothing)"));
  CHECK(line.nodes[1].notices == std::vector<Notice>{Notice::GaveUp});
}

TEST(relays_stay_silent_while_devices_reach_the_bridge) {
  Line line({kPlug, kLamp}, {true, true});
  line.run(5000);
  line.sent.clear();
  CHECK(line.nodes[0].session->set_value(1, 5).ok());
  line.run(1000);
  CHECK_EQ(line.sent.size(), size_t{2});
}

TEST(loss_meter_counts_only_what_a_relay_can_hear) {
  for (uint8_t first : {0, 1}) {  // the first broadcast, of a device that knows of the relay or not
    LossMeter meter;
    for (uint32_t i = 0; i < 50; ++i) meter.add(Seq{1, i}, first, true);
    CHECK_EQ(meter.percent(), 0u);
    for (uint32_t i = 50; i < 300; ++i) meter.add(Seq{1, i}, first + 2, true);
    CHECK(meter.percent() > 45 && meter.percent() <= 50);
  }
  LossMeter copies;
  copies.add(Seq{1, 1}, 1, true);
  copies.add(Seq{1, 1}, 3, true);
  CHECK_EQ(copies.percent(), 0u);
  copies.add(Seq{1, 3}, 1, true);  // one packet of two broadcasts never came
  CHECK_EQ(copies.percent(), 40u);
}

namespace {

struct RelayChip final : DevicePort {
  uint64_t now = 1000;
  DeviceFlash flash;
  std::optional<bool> hears_devices;
  std::deque<HeardFrame> heard;
  std::vector<Frame> sent;

  Mac mac() override { return kPlug; }
  uint64_t now_ms() override { return now; }
  WakeReason wake_reason() override { return WakeReason::Reset; }
  DeviceRtc take_rtc() override { return {}; }
  void keep_rtc(const DeviceRtc&) override {}
  std::optional<DeviceFlash> load() override { return flash; }
  bool save(const DeviceFlash& next) override {
    flash = next;
    return true;
  }
  bool start_radio(bool hears) override {
    hears_devices = hears;
    return true;
  }
  void stop_radio() override {}
  void set_channel(uint8_t) override {}
  void send(const Frame& frame) override { sent.push_back(frame); }
  std::optional<HeardFrame> receive() override {
    if (heard.empty()) return std::nullopt;
    HeardFrame next = std::move(heard.front());
    heard.pop_front();
    return next;
  }
  void deep_sleep(const Sleep&) override {}
  void restart() override {}
  void log(const char*) override {}
};

}  // namespace

TEST(driver_passes_frames_on_only_as_a_relay) {
  for (bool relay : {false, true}) {
    RelayChip chip;
    chip.flash.paired = 1;
    chip.flash.key = Key{{5}};
    chip.flash.bridge = kBridge;
    chip.flash.channel = 6;
    DeviceOptions options;
    options.stays_awake = true;
    options.relay = relay;
    DeviceDriver driver(chip, options);
    REQUIRE(driver.begin());
    driver.loop();
    driver.loop();
    chip.sent.clear();
    CHECK(chip.hears_devices == relay);
    chip.heard.push_back({kFar, frame(PacketType::Report, kFar)});
    driver.loop();
    CHECK_EQ(chip.sent.size(), size_t{relay});
  }

  RelayChip chip;
  DeviceOptions sleeper;
  sleeper.relay = true;
  DeviceDriver driver(chip, sleeper);
  CHECK(!driver.begin());
}

// The time that a report of the node at this place takes, or 0 if none arrives
static uint32_t report(Line& line, size_t place, int32_t value) {
  DeviceSession& session = *line.nodes[place - 1].session;
  CHECK(session.set_value(1, value).ok());
  for (uint32_t took = 1; took < 4000; ++took) {
    line.run(1);
    if (line.value_of(place) == std::to_string(value) && session.idle()) return took;
  }
  return 0;
}

static size_t sent_from(const Line& line, size_t place, bool long_range) {
  return static_cast<size_t>(std::count_if(line.sent.begin(), line.sent.end(), [&](const Line::Air& a) {
    return a.from == place && a.frame.long_range == long_range;
  }));
}

TEST(long_range_reaches_the_bridge_without_a_relay) {
  Line line({kPlug, kFar}, {false, false}, {false, true});
  line.bridge_hears_far = true;
  REQUIRE(report(line, 2, 20) > 0);  // its description goes first
  line.sent.clear();
  CHECK(report(line, 2, 21) < 10);
  CHECK_EQ(sent_from(line, 2, true), 1u);
  CHECK_EQ(sent_from(line, 0, true), 1u);
  CHECK_EQ(sent_from(line, 2, false) + sent_from(line, 0, false), 0u);
  CHECK(line.nodes[1].session->uses_long_range());
  CHECK(line.last_on("espnow2mqtt/" + mac_text(kFar) + "/diagnostics").find("\"long_range\":true") !=
        std::string::npos);
  // The bridge goes on in the normal mode with the others
  REQUIRE(report(line, 1, 5) > 0);
  CHECK_EQ(sent_from(line, 1, true), 0u);
  CHECK(line.last_on("espnow2mqtt/" + mac_text(kPlug) + "/diagnostics").find("long_range") ==
        std::string::npos);
}

TEST(long_range_ends_if_the_bridge_does_not_hear_it) {
  Line line({kFar}, {false}, {true});
  REQUIRE(report(line, 1, 20) > 0);
  CHECK(!line.nodes[0].session->uses_long_range());
  line.sent.clear();
  CHECK(report(line, 1, 21) < 10);
  CHECK_EQ(sent_from(line, 1, true), 0u);

  // Somebody turns it on for the bridge. A single try finds out.
  line.bridge_hears_far = true;
  for (int32_t i = 0; i < 40; ++i) REQUIRE(report(line, 1, 100 + i) > 0);
  CHECK(line.nodes[0].session->uses_long_range());
  line.bridge_hears_far = false;
  REQUIRE(report(line, 1, 200) > 0);
  CHECK(!line.nodes[0].session->uses_long_range());
  // As long as it is off, it costs one try now and then
  line.sent.clear();
  for (int32_t i = 0; i < 66; ++i) REQUIRE(report(line, 1, 300 + i) > 0);
  CHECK_EQ(sent_from(line, 1, true), 2u);
}

TEST(long_range_goes_on_after_deep_sleep) {
  for (const bool hears : {true, false}) {
    Line line({kFar}, {false}, {true});
    line.bridge_hears_far = hears;
    REQUIRE(report(line, 1, 20) > 0);
    Line::Node& node = line.nodes[0];
    DeviceRtc rtc = node.session->sleep();
    node.session.emplace(*DeviceSession::wake(node.config, rtc));
    line.sent.clear();
    CHECK(report(line, 1, 21) < 10);
    CHECK_EQ(sent_from(line, 1, hears), 1u);
    CHECK_EQ(sent_from(line, 1, !hears), 0u);
  }
}

// Only the hop that needs it. The bridge has to hear it only if a device or a relay uses it there.
TEST(long_range_works_on_each_side_of_a_relay) {
  // The device is two places from the relay. The bridge doesn't hear that mode.
  Line far_device({kPlug, kLamp, kFar}, {true, false, false}, {true, false, true});
  far_device.off = {2};
  REQUIRE(report(far_device, 3, 20) > 0);
  far_device.sent.clear();
  CHECK(report(far_device, 3, 21) > 0);
  CHECK(far_device.nodes[2].session->uses_long_range());
  CHECK(!far_device.nodes[0].session->uses_long_range());
  CHECK_EQ(sent_from(far_device, 0, true), 0u);

  // The relay is two places from the bridge
  Line far_relay({kLamp, kPlug, kFar}, {false, true, false}, {false, true, false});
  far_relay.off = {1};
  far_relay.bridge_hears_far = true;
  REQUIRE(report(far_relay, 3, 20) > 0);
  CHECK(far_relay.nodes[1].session->uses_long_range());
  CHECK_EQ(sent_from(far_relay, 3, true), 0u);
  CHECK_EQ(sent_from(far_relay, 0, false), 0u);
}
