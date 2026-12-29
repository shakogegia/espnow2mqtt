#include <algorithm>
#include <set>

#include "check.h"
#include "espnow2mqtt/device.h"
#include "espnow2mqtt/pairing.h"

using namespace e2m;

namespace {

const Mac kDeviceMac = {0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc3};
const Mac kBridgeMac = {0x34, 0x85, 0x18, 0x0d, 0x0e, 0x0f};
const Key kKey = {{7, 7, 7}};
constexpr uint8_t kHome = 6;

enum Id : uint8_t { kTemperature = 1, kDoor, kButton, kRelay };

DeviceConfig config(bool listening = false) {
  DeviceConfig c;
  c.mac = kDeviceMac;
  c.listening = listening;
  c.description.name = "Node";
  auto add = [&](uint8_t id, EntityKind kind, const char* key) {
    Entity e;
    e.id = id;
    e.kind = kind;
    e.key = key;
    c.description.entities.push_back(e);
  };
  add(kTemperature, EntityKind::Sensor, "temperature");
  add(kDoor, EntityKind::BinarySensor, "door");
  add(kButton, EntityKind::Event, "button");
  c.description.entities.back().options = {"press", "hold"};
  add(kRelay, EntityKind::Switch, "relay");
  return c;
}

DeviceFlash paired_flash() {
  DeviceFlash flash;
  flash.epoch = 4;
  flash.key = kKey;
  flash.bridge = kBridgeMac;
  flash.paired = 1;
  flash.channel = kHome;
  return flash;
}

// What an application does with a session, and a bridge that answers by hand.
struct Rig {
  DeviceSession session;
  uint64_t now = 100;
  DeviceFlash flash = paired_flash();
  uint32_t bridge_epoch = 9;
  uint32_t bridge_counter = 0;
  Key key = kKey;
  DeviceEffects last;  // of the last step

  // Takes the step that saves the epoch, if there is one.
  explicit Rig(DeviceSession s) : session(std::move(s)) {
    if (!session.idle()) tick();
  }
  explicit Rig(bool listening = false)
      : Rig(*DeviceSession::boot(config(listening), paired_flash())) {}

  DeviceEffects& keep(DeviceEffects effects) {
    if (effects.save) flash = *effects.save;
    last = std::move(effects);
    return last;
  }

  DeviceEffects& tick(uint64_t ms = 0) {
    now += ms;
    return keep(session.tick(now));
  }

  // The packet that the last step sent.
  Packet sent() {
    CHECK(last.send.has_value());
    if (!last.send) return Packet{};
    Result<Packet> packet = open(key, last.send->bytes);
    CHECK(packet.ok());
    return packet ? *packet : Packet{};
  }

  Bytes sealed(PacketType type, ByteView payload, uint32_t peer_epoch) {
    const Header header{type, kBridgeMac, Seq{bridge_epoch, bridge_counter++}, peer_epoch, 0, 2};
    Result<Bytes> frame = seal(key, header, payload);
    return frame ? *frame : Bytes();
  }

  DeviceEffects& hear(PacketType type, ByteView payload) {
    ++now;
    return keep(session.receive(sealed(type, payload, flash.epoch), kBridgeMac, now));
  }
  DeviceEffects& hear(const Ack& ack) { return hear(PacketType::Ack, encode(ack)); }
  DeviceEffects& hear(const State& state) { return hear(PacketType::State, encode(state)); }
  DeviceEffects& hear(const Set& set) { return hear(PacketType::Set, *encode(set)); }

  // Answers the last packet.
  DeviceEffects& ack() { return hear(Ack{sent().header.seq.counter}); }

  Hello hello() {
    Packet packet = sent();
    CHECK_EQ(packet.header.type, PacketType::Hello);
    Result<Hello> hello = decode_hello(packet.payload);
    CHECK(hello.ok());
    return hello ? *hello : Hello{};
  }

  std::vector<ReportItem> report() {
    Packet packet = sent();
    CHECK_EQ(packet.header.type, PacketType::Report);
    Result<Report> report = decode_report(packet.payload);
    CHECK(report.ok());
    return report ? report->items : std::vector<ReportItem>{};
  }

  // Lets a request go unanswered until the session gives up. Returns the
  // channels that it tried, without repeats in a row.
  std::vector<uint8_t> ignore() {
    std::vector<uint8_t> channels;
    for (int i = 0; i < 10000 && !(last.notice == Notice::GaveUp); ++i) {
      if (last.channel) channels.push_back(*last.channel);
      tick(1);
    }
    CHECK(last.notice == Notice::GaveUp);
    return channels;
  }
};

Ack flag(uint32_t in_reply_to, bool Ack::*member) {
  Ack ack{in_reply_to};
  ack.*member = true;
  return ack;
}

}  // namespace

// Epoch, counter and sleep

TEST(device_saves_a_raised_epoch_before_its_first_frame) {
  Result<DeviceSession> session = DeviceSession::boot(config(), paired_flash());
  REQUIRE_OK(session);
  CHECK(!session->idle());
  REQUIRE_OK(session->set_value(kTemperature, 21.5f));
  DeviceEffects first = session->tick(1);
  REQUIRE(first.save.has_value());
  CHECK_EQ(first.save->epoch, 5u);
  CHECK(!first.send.has_value());

  DeviceEffects second = session->tick(1);
  CHECK(!second.save.has_value());
  CHECK(second.channel == kHome);
  REQUIRE(second.send.has_value());
  CHECK(second.send->to == kBridgeMac);
  Result<Packet> packet = open(kKey, second.send->bytes);
  REQUIRE_OK(packet);
  CHECK(packet->header.seq == Seq{5, 0});
  CHECK_EQ(packet->header.peer_epoch, 0u);
  CHECK(decode_report(packet->payload)->items ==
        std::vector<ReportItem>{{kTemperature, 21.5f}});
}

TEST(device_continues_its_counter_after_deep_sleep_only_once) {
  Rig rig;
  REQUIRE_OK(rig.session.set_value(kTemperature, 1.0f));
  rig.tick();
  const Seq used = rig.sent().header.seq;
  rig.ack();
  CHECK(rig.session.idle());

  DeviceRtc rtc = rig.session.sleep();
  CHECK(rig.session.set_value(kTemperature, 2.0f).ok());
  CHECK(!rig.tick(1000).send.has_value());

  DeviceRtc copy = rtc;
  Result<DeviceSession> woken = DeviceSession::wake(config(), rtc);
  REQUIRE_OK(woken);
  Rig second(std::move(*woken));
  REQUIRE_OK(second.session.set_value(kTemperature, 3.0f));
  DeviceEffects& effects = second.tick();
  CHECK(!effects.save.has_value());
  second.sent();
  const Header header = second.sent().header;
  CHECK_EQ(header.seq.epoch, used.epoch);
  CHECK(used < header.seq);
  CHECK_EQ(header.peer_epoch, 9u);

  // wake() cleared the memory, so a crash now leads to a new epoch.
  CHECK_ERROR(DeviceSession::wake(config(), rtc), Error::NoSavedState);
  copy.counter ^= 1;
  CHECK_ERROR(DeviceSession::wake(config(), copy), Error::NoSavedState);
  DeviceRtc never_used{};
  CHECK_ERROR(DeviceSession::wake(config(), never_used), Error::NoSavedState);
}

TEST(a_session_that_never_saved_its_epoch_has_nothing_to_sleep_with) {
  DeviceRtc rtc = DeviceSession::boot(config(), paired_flash())->sleep();
  CHECK_ERROR(DeviceSession::wake(config(), rtc), Error::NoSavedState);
}

TEST(device_refuses_a_config_that_the_bridge_would_refuse) {
  DeviceConfig c = config();
  c.description.entities[0].key = "e2m_x";
  CHECK_ERROR(DeviceSession::boot(c, DeviceFlash{}), Error::ReservedKey);
  c = config();
  c.description.entities[0].key = "Bad";
  CHECK_ERROR(DeviceSession::boot(c, DeviceFlash{}), Error::BadKey);
  c = config();
  c.pairing_code = std::string(33, 'x');
  CHECK_ERROR(DeviceSession::boot(c, DeviceFlash{}), Error::TooLarge);
}

// Requests

TEST(device_resends_the_same_packet_until_its_answer_arrives) {
  Rig rig;
  REQUIRE_OK(rig.session.add_event(kButton, 1));
  Bytes frame = rig.tick().send->bytes;
  CHECK(!rig.tick(49).send.has_value());
  DeviceEffects& resent = rig.tick(1);
  REQUIRE(resent.send.has_value());
  set_tries(frame, 1);  // the only difference
  CHECK_EQ(resent.send->bytes, frame);
  CHECK(resent.send->to == kBroadcast);

  const uint32_t counter = rig.sent().header.seq.counter;
  rig.hear(Ack{counter + 1});
  CHECK(!rig.session.idle());
  Bytes other_boot = rig.sealed(PacketType::Ack, encode(Ack{counter}), rig.flash.epoch - 1);
  rig.session.receive(other_boot, kBridgeMac, rig.now);
  CHECK(!rig.session.idle());
  Bytes forged = rig.sealed(PacketType::Ack, encode(Ack{counter}), rig.flash.epoch);
  forged.back() ^= 1;
  rig.session.receive(forged, kBridgeMac, rig.now);
  CHECK(!rig.session.idle());

  rig.hear(Ack{counter});
  CHECK(rig.session.idle());
  CHECK(!rig.tick(5000).send.has_value());
}

TEST(resync_sends_the_same_content_with_the_new_epoch_and_a_new_counter) {
  Rig rig;
  REQUIRE_OK(rig.session.add_event(kButton, 1));
  rig.tick();
  const Header old = rig.sent().header;
  rig.hear(flag(old.seq.counter, &Ack::resync));
  const Header renewed = rig.sent().header;
  CHECK(old.seq < renewed.seq);
  CHECK_EQ(renewed.peer_epoch, 9u);
  CHECK(rig.report() == std::vector<ReportItem>{{kButton, EnumIndex{1}}});
  rig.ack();
  CHECK(rig.session.idle());
}

TEST(a_late_resync_does_not_send_an_event_again) {
  Rig rig;
  REQUIRE_OK(rig.session.add_event(kButton, 1));
  rig.tick();
  const uint32_t counter = rig.sent().header.seq.counter;
  rig.now += kRequestLifetimeMs - 1;
  rig.hear(flag(counter, &Ack::resync));
  CHECK(rig.last.notice == Notice::GaveUp);
  CHECK(!rig.last.send.has_value());
  CHECK(!rig.tick(1000).send.has_value());
}

TEST(a_device_that_was_busy_does_not_resend_an_old_event) {
  Rig rig;
  REQUIRE_OK(rig.session.add_event(kButton, 1));
  rig.tick();
  CHECK(!rig.tick(kRequestLifetimeMs).send.has_value());
  CHECK(rig.last.notice == Notice::GaveUp);
}

TEST(describe_again_sends_the_description_and_then_the_report) {
  Rig rig;
  REQUIRE_OK(rig.session.set_value(kDoor, true));
  rig.tick();
  rig.hear(flag(rig.sent().header.seq.counter, &Ack::describe_again));
  Packet describe = rig.sent();
  CHECK_EQ(describe.header.type, PacketType::Describe);
  DescribeAssembler assembler;
  Result<std::optional<Bytes>> encoded =
      assembler.add(describe.header.desc_hash, describe.payload);
  REQUIRE_OK(encoded);
  REQUIRE(encoded->has_value());
  CHECK(*decode_description(**encoded) == config().description);
  rig.ack();
  CHECK(rig.report() == std::vector<ReportItem>{{kDoor, true}});
  rig.ack();
  CHECK(rig.session.idle());
}

TEST(a_bridge_that_never_uses_a_packet_does_not_keep_the_device_awake) {
  Rig rig;
  REQUIRE_OK(rig.session.add_event(kButton, 0));
  rig.tick();
  int answers = 0;
  while (rig.last.send && answers < 100) {
    ++answers;
    rig.hear(flag(rig.sent().header.seq.counter, &Ack::resync));
  }
  CHECK_EQ(answers, 6);
  CHECK(rig.last.notice == Notice::GaveUp);
  CHECK(rig.session.idle());
}

// Queue

TEST(newest_value_wins_and_events_never_merge) {
  Rig rig;
  REQUIRE_OK(rig.session.set_value(kTemperature, 1.0f));
  REQUIRE_OK(rig.session.add_event(kButton, 0));
  REQUIRE_OK(rig.session.add_event(kButton, 0));
  REQUIRE_OK(rig.session.set_value(kTemperature, 2.0f));
  rig.tick();
  const ReportItem press{kButton, EnumIndex{0}};
  CHECK(rig.report() == (std::vector<ReportItem>{{kTemperature, 2.0f}, press, press}));

  // The value in the air stays what it was. The next one follows.
  REQUIRE_OK(rig.session.set_value(kTemperature, 3.0f));
  REQUIRE_OK(rig.session.set_value(kTemperature, 4.0f));
  CHECK(rig.report()[0] == (ReportItem{kTemperature, 2.0f}));
  rig.ack();
  CHECK(rig.report() == std::vector<ReportItem>{{kTemperature, 4.0f}});
  rig.ack();
  CHECK(rig.session.idle());
}

TEST(fast_measurements_leave_the_radio_to_others) {
  Rig rig(true);
  rig.tick();
  rig.ack();  // the first Hello
  CHECK(rig.session.set_value(kTemperature, 1.0f));
  rig.tick();
  rig.ack();

  // One that comes a moment later waits, and the newest one goes
  for (float value = 2; value <= 24; ++value) {
    CHECK(rig.session.set_value(kTemperature, value));
    CHECK(!rig.tick(10).send);
    CHECK(rig.session.idle());
  }
  rig.tick(20);
  CHECK_EQ(rig.report().size(), 1u);
  CHECK(rig.report()[0].value == Value(24.0f));

  // The bridge didn't use it, so it goes again at once
  rig.hear(flag(rig.sent().header.seq.counter, &Ack::resync));
  CHECK(rig.report()[0].value == Value(24.0f));
  rig.ack();

  // A door doesn't wait, and takes the measurement along
  CHECK(rig.session.set_value(kTemperature, 25.0f));
  CHECK(!rig.tick().send);
  CHECK(rig.session.set_value(kDoor, true));
  CHECK(!rig.session.idle());
  rig.tick();
  CHECK_EQ(rig.report().size(), 2u);
  rig.ack();
  CHECK(rig.session.add_event(kButton, 0));
  rig.tick();
  CHECK_EQ(rig.report().size(), 1u);
}

TEST(a_sleeping_device_does_not_stay_awake_for_a_second_measurement) {
  Rig rig;
  CHECK(rig.session.set_value(kTemperature, 1.0f));
  rig.tick();
  rig.ack();
  CHECK(rig.session.set_value(kTemperature, 2.0f));
  CHECK(!rig.session.idle());
  CHECK(rig.tick().send.has_value());
}

TEST(a_value_that_was_replaced_in_the_air_is_not_sent_again) {
  Rig rig;
  REQUIRE_OK(rig.session.set_value(kTemperature, 1.0f));
  rig.tick();
  REQUIRE_OK(rig.session.set_value(kTemperature, 2.0f));
  rig.hear(flag(rig.sent().header.seq.counter, &Ack::resync));
  CHECK(rig.report() == std::vector<ReportItem>{{kTemperature, 2.0f}});
}

TEST(events_and_calls_keep_their_order) {
  Rig rig;
  REQUIRE_OK(rig.session.add_event(kButton, 0));
  REQUIRE_OK(rig.session.add_call(Call{"light.toggle", "light.desk", ""}));
  REQUIRE_OK(rig.session.add_event(kButton, 1));
  rig.tick();
  CHECK(rig.report() == std::vector<ReportItem>{{kButton, EnumIndex{0}}});
  rig.ack();
  Result<Call> call = decode_call(rig.sent().payload);
  CHECK_EQ(rig.sent().header.type, PacketType::Call);
  REQUIRE_OK(call);
  CHECK_EQ(call->action, std::string("light.toggle"));
  rig.ack();
  CHECK(rig.report() == std::vector<ReportItem>{{kButton, EnumIndex{1}}});
}

TEST(device_refuses_inputs_that_the_bridge_would_refuse) {
  Rig rig;
  CHECK_ERROR(rig.session.set_value(99, true), Error::UnknownEntity);
  CHECK_ERROR(rig.session.set_value(kButton, EnumIndex{0}), Error::BadValue);
  CHECK_ERROR(rig.session.set_value(kTemperature, std::string(64, 'x')), Error::BadString);
  CHECK_ERROR(rig.session.add_event(kButton, 2), Error::BadValue);
  CHECK_ERROR(rig.session.add_event(kDoor, 0), Error::BadValue);
  CHECK_ERROR(rig.session.add_call(Call{"light", "", ""}), Error::BadAction);
  CHECK_ERROR(rig.session.watch({"light/desk"}), Error::BadPath);
  std::vector<std::string> many;
  for (char c = 'a'; c < 'a' + 20; ++c) many.push_back(std::string("sensor.a_long_name_") + c);
  CHECK_ERROR(rig.session.watch(many), Error::TooLarge);
  for (size_t i = 0; i < kMaxQueuedEvents; ++i) CHECK(rig.session.add_event(kButton, 0).ok());
  CHECK_ERROR(rig.session.add_event(kButton, 0), Error::QueueFull);
  CHECK(rig.session.set_value(kDoor, true).ok());

  Rig fresh(*DeviceSession::boot(config(), DeviceFlash{}));
  CHECK_ERROR(fresh.session.add_event(kButton, 0), Error::NotPaired);
  CHECK(fresh.session.set_value(kDoor, true).ok());
  CHECK(!fresh.tick().send.has_value());
  CHECK(fresh.session.idle());
}

// Channel search

TEST(device_searches_every_channel_and_then_gives_up) {
  Rig rig;
  REQUIRE_OK(rig.session.add_event(kButton, 0));
  REQUIRE_OK(rig.session.set_value(kDoor, true));
  const uint64_t start = rig.now;
  rig.tick();
  std::vector<uint8_t> channels = rig.ignore();
  CHECK(rig.now - start < kRequestLifetimeMs);
  CHECK_EQ(channels[0], kHome);
  CHECK_EQ((std::set<uint8_t>(channels.begin(), channels.end()).size()), 13u);
  CHECK(rig.session.idle());
  CHECK(!rig.tick(100000).send.has_value());

  // The event is gone. The value is still true and goes out with the next input.
  REQUIRE_OK(rig.session.set_value(kTemperature, 1.0f));
  rig.tick();
  CHECK(rig.report() == (std::vector<ReportItem>{{kDoor, true}, {kTemperature, 1.0f}}));
}

TEST(device_stays_longer_where_the_bridge_answered_a_moment_ago) {
  Rig rig(true);
  const auto stay = [&rig] {
    const uint64_t start = rig.now;
    while (rig.last.channel.value_or(kHome) == kHome && rig.now - start < 5000) rig.tick(1);
    return rig.now - start;
  };
  rig.tick();
  rig.ack();

  // It could be a relay, and the devices behind it need it here
  REQUIRE_OK(rig.session.set_value(kDoor, true));
  const uint64_t start = rig.now;
  rig.tick();
  CHECK(stay() >= 1200);
  const std::vector<uint8_t> channels = rig.ignore();
  CHECK(rig.now - start < kRequestLifetimeMs);
  CHECK_EQ((std::set<uint8_t>(channels.begin(), channels.end()).size()), 13u);

  // After a search that failed, it doesn't wait again
  rig.tick(6000);
  CHECK(rig.last.send.has_value());
  CHECK(stay() < 400);
}

TEST(device_remembers_the_channel_where_it_was_answered) {
  Rig rig;
  REQUIRE_OK(rig.session.set_value(kDoor, true));
  rig.tick();
  while (rig.last.channel != 11) rig.tick(1);
  rig.ack();
  REQUIRE(rig.last.save.has_value());
  CHECK_EQ(rig.last.save->channel, 11);

  DeviceRtc rtc = rig.session.sleep();
  Rig woken(*DeviceSession::wake(config(), rtc));
  REQUIRE_OK(woken.session.set_value(kDoor, false));
  CHECK(woken.tick().channel == 11);
}

// Transmit power

namespace {

// A board that can lower its power, near a bridge that hears only some of the frames.
struct PowerRig : Rig {
  bool low = false;
  bool hears_full = false;
  bool hears_low = true;
  uint8_t home = kHome;
  uint8_t channel = 0;
  int sent_at_full = 0;
  int sent_at_low = 0;

  static DeviceConfig with_power(bool listening) {
    DeviceConfig c = config(listening);
    c.can_lower_power = true;
    return c;
  }
  explicit PowerRig(bool listening = false)
      : Rig(*DeviceSession::boot(with_power(listening), paired_flash())) {}
  explicit PowerRig(DeviceRtc rtc) : Rig(*DeviceSession::wake(with_power(false), rtc)) {}

  // One packet. False if the device gave up.
  bool report() {
    sent_at_full = sent_at_low = 0;
    CHECK(session.set_value(kTemperature, static_cast<float>(now)).ok());
    tick(1);
    while (true) {
      if (last.channel) channel = *last.channel;
      if (last.low_power) low = *last.low_power;
      if (last.notice == Notice::GaveUp) return false;
      if (last.send) {
        ++(low ? sent_at_low : sent_at_full);
        if (channel == home && (low ? hears_low : hears_full)) {
          ack();
          return true;
        }
      }
      tick(1);
    }
  }
};

}  // namespace

TEST(a_device_that_is_heard_only_at_low_power_stays_with_it) {
  PowerRig rig;
  for (int i = 0; i < 3; ++i) {
    CHECK(!rig.session.prefers_low_power());
    CHECK(rig.report());
    CHECK_EQ(rig.sent_at_full, 4);
    CHECK_EQ(rig.sent_at_low, 1);
  }
  CHECK(rig.session.prefers_low_power());
  CHECK(rig.report());
  CHECK_EQ(rig.sent_at_full, 0);

  PowerRig woken(rig.session.sleep());
  CHECK(woken.session.prefers_low_power());
  CHECK(woken.report());
  CHECK_EQ(woken.sent_at_full, 0);
  CHECK_EQ(woken.sent_at_low, 1);
}

TEST(a_device_that_is_heard_at_full_power_keeps_its_range) {
  PowerRig rig;
  rig.hears_full = true;
  CHECK(rig.report());
  CHECK_EQ(rig.sent_at_low, 0);

  // Something disturbs it twice, and then not any more
  rig.hears_full = false;
  CHECK(rig.report());
  CHECK(rig.report());
  rig.hears_full = true;
  for (int i = 0; i < 5; ++i) {
    CHECK(rig.report());
    CHECK_EQ(rig.sent_at_low, 0);
  }
  rig.hears_full = false;
  CHECK(rig.report());
  CHECK(rig.report());
  CHECK(!rig.session.prefers_low_power());
}

TEST(a_device_goes_back_to_full_power_when_low_power_does_not_reach_the_bridge) {
  PowerRig rig;
  for (int i = 0; i < 3; ++i) rig.report();
  CHECK(rig.session.prefers_low_power());
  // Somebody took it to another room
  rig.hears_low = false;
  rig.hears_full = true;
  CHECK(rig.report());
  CHECK_EQ(rig.sent_at_low, 4);
  CHECK_EQ(rig.sent_at_full, 1);
  CHECK(!rig.session.prefers_low_power());
  CHECK(rig.report());
  CHECK_EQ(rig.sent_at_low, 0);
}

TEST(a_device_searches_with_the_other_power_after_a_search_that_failed) {
  PowerRig rig;
  rig.home = 11;
  const uint64_t start = rig.now;
  CHECK(!rig.report());
  CHECK(rig.now - start < kRequestLifetimeMs);
  CHECK_EQ(rig.sent_at_low, 4);  // where the bridge was
  // The device is on a battery, and skips the next search
  CHECK(!rig.report());
  CHECK_EQ(rig.sent_at_full, 4);
  CHECK_EQ(rig.sent_at_low, 0);
  CHECK(rig.report());
  CHECK(rig.low);
  CHECK(!rig.session.prefers_low_power());  // that proves little about the power
  CHECK(rig.report());
  CHECK_EQ(rig.sent_at_low, 1);
}

TEST(a_chip_that_cannot_lower_its_power_never_has_to) {
  Rig rig;
  REQUIRE_OK(rig.session.set_value(kDoor, true));
  rig.tick();
  while (rig.last.notice != Notice::GaveUp) {
    CHECK(!rig.last.low_power.has_value());
    rig.tick(1);
  }
}

TEST(device_follows_a_restored_bridge_to_its_new_address) {
  const Mac kNewBridge = {0x34, 0x85, 0x18, 0x99, 0x99, 0x99};
  Rig rig;
  REQUIRE_OK(rig.session.set_value(kDoor, true));
  rig.tick();
  CHECK(rig.last.send->to == kBridgeMac);
  rig.tick(50);
  CHECK(rig.last.send->to == kBroadcast);  // the new bridge can hear this one
  const uint32_t counter = rig.sent().header.seq.counter;

  auto answer = [&](const Key& key) {
    const Header header{PacketType::Ack, kNewBridge, Seq{70000, 0}, rig.flash.epoch, 0, 2};
    return rig.keep(rig.session.receive(*seal(key, header, encode(Ack{counter})), kNewBridge, rig.now));
  };
  answer(Key{{8, 8, 8}});  // somebody else
  CHECK(!rig.last.save.has_value());
  CHECK(!rig.session.idle());
  answer(kKey);
  REQUIRE(rig.last.save.has_value());
  CHECK(rig.last.save->bridge == kNewBridge);
  CHECK(rig.last.save->key.bytes == kKey.bytes);
  CHECK(rig.session.idle());

  REQUIRE_OK(rig.session.set_value(kDoor, false));
  rig.tick();
  CHECK(rig.last.send->to == kNewBridge);
}

TEST(device_searches_less_often_while_the_bridge_is_gone) {
  std::vector<size_t> tried;
  DeviceRtc rtc;
  Rig rig;
  for (int wake = 0; wake < 14; ++wake) {
    REQUIRE_OK(rig.session.set_value(kDoor, true));
    rig.tick();
    tried.push_back(rig.ignore().size());
    rtc = rig.session.sleep();
    Result<DeviceSession> next = DeviceSession::wake(config(), rtc);
    REQUIRE_OK(next);
    rig = Rig(std::move(*next));
  }
  std::string pattern;
  for (size_t channels : tried) pattern += channels > 1 ? 'S' : '.';
  CHECK_EQ(pattern, std::string("S.S...S......."));
}

// Commands

TEST(a_batch_is_applied_once_and_saved_first) {
  Rig rig;
  rig.session.poll();
  rig.tick();
  CHECK(!rig.hello().confirm.has_value());
  Set set{Ack{rig.sent().header.seq.counter}, Seq{9, 77}, {{kRelay, true}, {200, true}}};
  rig.hear(set);
  CHECK(rig.last.commands == std::vector<ReportItem>{{kRelay, true}});
  REQUIRE(rig.last.save.has_value());
  CHECK(rig.last.save->applied == set.batch);
  CHECK(rig.hello().confirm == set.batch);

  // The bridge did not get the confirm.
  set.ack.in_reply_to = rig.sent().header.seq.counter;
  rig.hear(set);
  CHECK(rig.last.commands.empty());
  CHECK(rig.hello().confirm == set.batch);
  rig.ack();
  CHECK(rig.session.idle());

  // Nor does a power loss apply it again.
  Rig rebooted(*DeviceSession::boot(config(), rig.flash));
  rebooted.session.poll();
  rebooted.tick();
  set.ack.in_reply_to = rebooted.sent().header.seq.counter;
  rebooted.hear(set);
  CHECK(rebooted.last.commands.empty());
  CHECK(rebooted.hello().confirm == set.batch);
}

TEST(waiting_commands_are_fetched_right_after_a_report) {
  Rig rig;
  REQUIRE_OK(rig.session.set_value(kDoor, true));
  rig.tick();
  rig.hear(flag(rig.sent().header.seq.counter, &Ack::commands_waiting));
  CHECK(!rig.hello().listening);
}

TEST(constant_reports_do_not_hold_up_a_hello) {
  Rig rig;
  rig.session.poll();
  std::string sent;
  for (int i = 0; i < 4; ++i) {
    REQUIRE_OK(rig.session.set_value(kTemperature, static_cast<float>(i)));
    if (i == 0) rig.tick();
    sent += rig.sent().header.type == PacketType::Hello ? 'H' : 'R';
    REQUIRE_OK(rig.session.set_value(kTemperature, 100.0f + static_cast<float>(i)));
    rig.ack();
  }
  CHECK_EQ(sent, std::string("RHRR"));
}

// Listening

TEST(a_listening_device_says_hello_at_least_every_minute) {
  Rig rig(true);
  rig.tick();
  CHECK(rig.hello().listening);
  rig.ack();
  uint64_t quiet = 0;
  while (!rig.tick(100).send && quiet < 100000) quiet += 100;
  CHECK(quiet > 30000);
  CHECK(quiet < 60000);
}

TEST(a_listening_device_with_a_short_presence_says_hello_more_often) {
  DeviceConfig with_presence = config(true);
  Entity presence;
  presence.id = static_cast<uint8_t>(with_presence.description.entities.size() + 1);
  presence.kind = EntityKind::Presence;
  presence.key = "car";
  presence.name = "Car";
  presence.range = Range{0, 30, 0};
  with_presence.description.entities.push_back(presence);
  Rig rig(*DeviceSession::boot(with_presence, paired_flash()));
  rig.tick();
  rig.ack();
  uint64_t quiet = 0;
  while (!rig.tick(100).send && quiet < 100000) quiet += 100;
  CHECK(quiet > 8000);
  CHECK(quiet <= 10000);
}

TEST(a_nudge_asks_for_four_hellos_per_second_at_most) {
  Rig rig(true);
  rig.tick();
  // Arrives before the answer, which may be older than the news.
  const uint32_t counter = rig.sent().header.seq.counter;
  rig.hear(flag(0, &Ack::nudge));
  CHECK(!rig.last.send.has_value());
  rig.hear(Ack{counter});
  CHECK(!rig.last.send.has_value());
  uint64_t waited = 0;
  while (!rig.tick(10).send && waited < 5000) waited += 10;
  CHECK(waited >= 220 && waited <= 250);
  rig.ack();
  CHECK(!rig.tick(5000).send.has_value());
  rig.hear(flag(0, &Ack::nudge));
  CHECK(rig.hello().listening);

  Rig sleepy;
  sleepy.tick();
  CHECK(!sleepy.hear(flag(0, &Ack::nudge)).send.has_value());
}

TEST(a_listening_device_tries_again_by_itself) {
  Rig rig(true);
  rig.tick();
  rig.ignore();
  uint64_t waited = 0;
  while (!rig.tick(100).send && waited < 60000) waited += 100;
  CHECK(waited >= 3000 && waited <= 6000);
}

// Or they would only be in each other's way, again and again
TEST(devices_that_started_together_do_not_try_again_together) {
  std::set<uint64_t> starts;
  for (uint8_t i = 0; i < 32; ++i) {
    DeviceConfig own = config(true);
    own.mac.back() = i;
    Rig rig(*DeviceSession::boot(own, paired_flash()));
    rig.tick();
    rig.ignore();
    while (!rig.tick(1).send) {
    }
    starts.insert(rig.now / 60);  // about how long all of them need the channel for one try
  }
  CHECK(starts.size() >= 16);
}

// States

TEST(an_unknown_state_is_asked_for_again_and_then_final) {
  Rig rig;
  REQUIRE_OK(rig.session.watch({"light.a", "light.b"}));
  const uint64_t start = rig.now;
  rig.tick();
  CHECK(rig.hello().paths == (std::vector<std::string>{"light.a", "light.b"}));
  rig.hear(State{Ack{rig.sent().header.seq.counter}, {std::nullopt, "on"}});
  REQUIRE(rig.last.states.size() == 1);
  CHECK_EQ(rig.last.states[0].path, std::string("light.b"));
  CHECK(rig.last.states[0].value == "on");
  CHECK(!rig.last.send.has_value());
  CHECK(!rig.tick(149).send.has_value());

  int asked = 0;
  while (!rig.session.idle() && asked < 100) {
    if (!rig.tick(1).send) continue;
    ++asked;
    CHECK(rig.hello().paths == std::vector<std::string>{"light.a"});
    rig.hear(State{Ack{rig.sent().header.seq.counter}, {std::nullopt}});
  }
  REQUIRE(rig.last.states.size() == 1);
  CHECK(!rig.last.states[0].value.has_value());
  CHECK(rig.now - start < 1000);
  CHECK(asked >= 3 && asked <= 6);
}

TEST(a_path_that_is_watched_twice_is_answered_once) {
  Rig rig;
  REQUIRE_OK(rig.session.watch({"light.desk", "light.desk"}));
  rig.tick();
  CHECK_EQ(rig.hello().paths.size(), size_t{1});
  rig.hear(State{Ack{rig.sent().header.seq.counter}, {"on"}});
  CHECK_EQ(rig.last.states.size(), size_t{1});
  CHECK(rig.session.idle());
  // It also takes room only once
  REQUIRE_OK(rig.session.watch(std::vector<std::string>(20, "sensor.a_long_name")));
}

TEST(states_that_did_not_fit_are_asked_for_at_once) {
  Rig rig(true);
  const std::vector<std::string> all = {"light.a", "light.b", "light.c", "light.d"};
  REQUIRE_OK(rig.session.watch(all));
  rig.tick();
  for (int round = 0; round < 2; ++round) {
    CHECK(rig.hello().paths == all);
    rig.hear(State{Ack{rig.sent().header.seq.counter}, {"1", "2"}});
    CHECK_EQ(rig.last.states.size(), 2u);
    // The answered ones stay in the list, because the bridge watches it.
    CHECK(rig.hello().paths ==
          (std::vector<std::string>{"light.c", "light.d", "light.a", "light.b"}));
    rig.hear(State{Ack{rig.sent().header.seq.counter}, {"3", "4"}});
    CHECK_EQ(rig.last.states.size(), 2u);
    CHECK(rig.session.idle());
    rig.now += 2000;
    rig.hear(flag(0, &Ack::nudge));
  }
}

// Pairing

namespace {

struct PairingRig : Rig {
  KeyPair bridge_keys = *generate_key_pair();
  std::string code;

  explicit PairingRig(const DeviceFlash& from, std::string device_code = "")
      : Rig(*DeviceSession::boot(with_code(std::move(device_code)), from)) {
    CHECK(session.start_pairing().ok());
    tick();
  }

  static DeviceConfig with_code(std::string code) {
    DeviceConfig c = config();
    c.pairing_code = std::move(code);
    return c;
  }

  // Answers the request in the last step and takes the new key.
  DeviceEffects& respond() {
    Result<Packet> request = open_plain(last.send->bytes);
    CHECK(request.ok());
    CHECK(last.send->to == kBroadcast);
    if (request->header.type == PacketType::CodePairReq) {
      const CodePairReq asked = *decode_code_pair_req(request->payload);
      const KeyPair own = *code_key_pair(code, asked.session, kDeviceMac);
      const CodePairingResult result = *derive_code_pairing(
          *shared_secret(own.private_key, asked.device), asked, own.public_key, kBridgeMac);
      key = result.key;
      return answer(PacketType::CodePairResp,
                    encode(CodePairResp{asked.device, own.public_key, result.confirm}));
    }
    CHECK_EQ(request->header.type, PacketType::PairReq);
    PublicKey device_key = *decode_pair_req(request->payload);
    PairingResult result = *derive_pairing(
        *shared_secret(bridge_keys.private_key, device_key),
        PairingTranscript{device_key, bridge_keys.public_key, kDeviceMac, kBridgeMac, code});
    key = result.key;
    return answer(PacketType::PairResp,
                  encode(PairResp{device_key, bridge_keys.public_key, result.confirm}));
  }

  DeviceEffects& answer(PacketType type, const Bytes& payload) {
    const Header header{type, kBridgeMac, Seq{77, bridge_counter++}, flash.epoch, 0, 2};
    return keep(session.receive(*frame_plain(header, payload), kBridgeMac, ++now));
  }

  // Goes on until the device sends another request, or gives up.
  void next_request() {
    do {
      tick(20);
    } while (!last.send && !last.notice);
  }
};

}  // namespace

TEST(device_pairs_and_keeps_the_key_once_the_bridge_used_it) {
  PairingRig rig(DeviceFlash{}, "1234");
  rig.code = "1234";
  CHECK(!rig.session.paired());
  rig.respond();
  CHECK(!rig.last.save.has_value());
  CHECK_EQ(rig.sent().header.type, PacketType::Describe);
  // The PairResp named epoch 77, but nothing authenticates it.
  CHECK_EQ(rig.sent().header.peer_epoch, 0u);

  rig.hear(flag(rig.sent().header.seq.counter, &Ack::resync));
  CHECK(!rig.last.save.has_value());
  CHECK_EQ(rig.sent().header.peer_epoch, 9u);
  rig.ack();
  CHECK(rig.last.notice == Notice::Paired);
  REQUIRE(rig.last.save.has_value());
  CHECK(rig.flash.key.bytes == rig.key.bytes);
  CHECK(rig.flash.bridge == kBridgeMac);
  CHECK(rig.session.paired());
  CHECK(rig.session.idle());
}

TEST(device_looks_for_a_bridge_with_both_powers_and_says_which) {
  Rig rig(*DeviceSession::boot(PowerRig::with_power(false), DeviceFlash{}));
  REQUIRE_OK(rig.session.start_pairing());
  bool low = false;
  for (int request = 0; request < 3 * 13; ++request) {
    rig.tick(request == 0 ? 0 : 120);
    if (rig.last.low_power) low = *rig.last.low_power;
    REQUIRE(rig.last.send.has_value());
    CHECK_EQ(low, request / 13 == 1);
    const Result<Header> header = peek_header(rig.last.send->bytes);
    REQUIRE_OK(header);
    CHECK_EQ(header->tries, low ? 1 : 0);
  }
}

TEST(a_device_that_lost_its_bridge_pairs_with_another_one_at_low_power) {
  PairingRig rig(paired_flash());
  Rig lost(*DeviceSession::boot(PowerRig::with_power(false), paired_flash()));
  REQUIRE_OK(lost.session.set_value(kDoor, true));
  lost.tick();
  lost.ignore();  // so it skips the next search
  static_cast<Rig&>(rig) = std::move(lost);
  REQUIRE_OK(rig.session.start_pairing());
  rig.tick();
  rig.respond();
  bool low = false;
  for (int i = 0; i < 400 && !low; ++i) low = rig.tick(1).low_power.value_or(false);
  CHECK(low);
  CHECK_EQ(rig.sent().header.type, PacketType::Describe);
}

TEST(device_keeps_its_old_key_when_pairing_fails) {
  PairingRig rig(paired_flash());
  rig.respond();
  // The bridge rebooted and forgot the new key.
  bool failed = false;
  std::set<uint8_t> channels;
  for (int i = 0; i < 70000 && !failed; ++i) {
    rig.tick(1);
    if (rig.last.channel) channels.insert(*rig.last.channel);
    failed = rig.last.notice == Notice::PairingFailed;
  }
  CHECK(failed);
  CHECK_EQ(channels.size(), 13u);
  CHECK(rig.flash.key.bytes == kKey.bytes);
  CHECK(rig.session.idle());

  rig.key = kKey;
  REQUIRE_OK(rig.session.set_value(kDoor, true));
  rig.tick();
  CHECK(rig.report() == std::vector<ReportItem>{{kDoor, true}});
}

TEST(device_refuses_a_bridge_without_the_code) {
  PairingRig rig(paired_flash(), "1234");
  rig.code = "4321";
  rig.respond();
  CHECK(!rig.last.save.has_value());
  CHECK(!rig.last.send.has_value());
  while (!rig.last.notice) rig.tick(100);
  CHECK(rig.last.notice == Notice::WrongPairingCode);
  CHECK(rig.flash.key.bytes == kKey.bytes);
}

TEST(device_with_a_code_also_asks_bridges_that_know_only_the_old_request) {
  for (const std::string& code : {std::string("204816"), std::string()}) {
    PairingRig rig(DeviceFlash{}, code);
    for (int request = 0; request < 4 * 13; ++request) {
      REQUIRE(rig.last.send.has_value());
      const Result<Header> header = peek_header(rig.last.send->bytes);
      REQUIRE_OK(header);
      const bool old = code.empty() || request / 13 % 2 == 1;
      CHECK_EQ(header->type, old ? PacketType::PairReq : PacketType::CodePairReq);
      const CodeSupport support = code.empty() ? CodeSupport::NoCode : CodeSupport::HasCode;
      CHECK_EQ(header->peer_epoch, old ? static_cast<uint32_t>(support) : 0u);
      rig.next_request();
    }
  }
}

TEST(device_with_a_code_pairs_with_an_old_bridge) {
  PairingRig rig(DeviceFlash{}, "204816");
  rig.code = "204816";
  while (peek_header(rig.last.send->bytes)->type != PacketType::PairReq) rig.next_request();
  rig.respond();
  CHECK_EQ(rig.sent().header.type, PacketType::Describe);
  rig.hear(flag(rig.sent().header.seq.counter, &Ack::resync));
  rig.ack();
  CHECK(rig.last.notice == Notice::Paired);
}

TEST(device_lets_nobody_try_more_than_three_codes_in_one_search) {
  for (const bool old : {false, true}) {
    PairingRig rig(DeviceFlash{}, "204816");
    std::set<Bytes> requests;
    int tries = 0;
    while (!rig.last.notice) {
      const PacketType wanted = old ? PacketType::PairReq : PacketType::CodePairReq;
      if (peek_header(rig.last.send->bytes)->type == wanted) {
        const Bytes payload = open_plain(rig.last.send->bytes)->payload;
        CHECK(requests.insert(payload).second);  // new keys each time
        rig.code = "00000" + std::to_string(tries++);
        rig.respond();
        CHECK(!rig.last.send.has_value());
        if (rig.last.notice) break;
      }
      rig.next_request();
      REQUIRE(tries <= 3);
    }
    CHECK_EQ(tries, 3);
    CHECK(rig.last.notice == Notice::WrongPairingCode);
    CHECK(!rig.session.paired());
  }
}

TEST(device_ignores_an_answer_to_another_device) {
  PairingRig rig{DeviceFlash{}};
  PairingRig other{DeviceFlash{}};
  other.respond();
  const Header header{PacketType::PairResp, kBridgeMac, Seq{77, 0}, 1, 0, 2};
  PublicKey stranger{};
  stranger[0] = 9;
  Bytes payload = encode(PairResp{stranger, rig.bridge_keys.public_key, {}});
  CHECK(!rig.keep(rig.session.receive(*frame_plain(header, payload), kBridgeMac, ++rig.now)).send);
}

TEST(a_device_knows_if_the_bridge_answers) {
  for (bool listening : {false, true}) {
    Rig rig(listening);
    CHECK(!rig.session.connected());
    REQUIRE_OK(rig.session.set_value(kDoor, true));
    while (!rig.last.send) rig.tick(1);
    rig.ack();
    CHECK(rig.session.connected());

    // One lost packet means nothing yet
    REQUIRE_OK(rig.session.set_value(kDoor, false));
    while (!rig.last.send) rig.tick(1);
    rig.tick(100);
    CHECK(rig.session.connected());
    rig.ignore();
    CHECK(!rig.session.connected());

    // A bridge without MQTT is there, too
    REQUIRE_OK(rig.session.set_value(kDoor, true));
    while (!rig.last.send) rig.tick(1);
    rig.hear(flag(rig.sent().header.seq.counter, &Ack::resync));
    CHECK(rig.session.connected());
  }
}

TEST(a_busy_device_does_not_think_that_the_bridge_is_gone) {
  Rig rig;
  REQUIRE_OK(rig.session.set_value(kDoor, true));
  rig.tick();
  rig.ack();
  REQUIRE_OK(rig.session.set_value(kDoor, false));
  rig.tick();
  rig.tick(kRequestLifetimeMs);
  CHECK(rig.last.notice == Notice::GaveUp);
  CHECK(rig.session.connected());
}

TEST(a_forgotten_device_drops_its_key_and_what_waits) {
  for (bool listening : {false, true}) {
    Rig rig(listening);
    CHECK(rig.session.add_event(kButton, 0).ok());
    while (!rig.last.send) rig.tick(1);
    const uint32_t counter = rig.sent().header.seq.counter;

    // An answer to another packet changes nothing
    Ack old{counter + 1};
    old.forgotten = true;
    rig.hear(old);
    CHECK(rig.session.paired());

    Ack forgotten{counter};
    forgotten.forgotten = true;
    rig.hear(forgotten);
    CHECK(rig.last.notice == Notice::Forgotten);
    CHECK(!rig.session.paired());
    CHECK(!rig.session.connected());
    CHECK(rig.session.idle());
    REQUIRE(rig.last.save.has_value());
    CHECK_EQ(rig.flash.paired, 0);
    CHECK(rig.flash.key.bytes == Key{}.bytes);
    CHECK_EQ(rig.flash.epoch, 5u);
    CHECK(!rig.tick(60000).send);
    CHECK_ERROR(rig.session.add_event(kButton, 0), Error::NotPaired);
  }
}

// An ESP8266 with ESPHome has moved its pairing out of ESPHome's preferences.
TEST(old_flash_counts_until_it_has_moved_and_if_an_older_version_ran_again) {
  DeviceFlash old;
  old.paired = 1;
  old.epoch = 7;
  old.key.bytes.fill(1);
  CHECK(old_flash_counts(old, nullptr));
  CHECK(old_flash_counts(DeviceFlash{}, nullptr));

  // It has moved. Until the old place is empty, the device may have gone on.
  DeviceFlash moved = old;
  CHECK(!old_flash_counts(old, &moved));
  moved.epoch = 9;
  CHECK(!old_flash_counts(old, &moved));
  CHECK(!old_flash_counts(DeviceFlash{}, &moved));

  // An older version went on from where it was
  old.epoch = 10;
  CHECK(old_flash_counts(old, &moved));
  // or found nothing and was paired again
  old.epoch = 1;
  old.key.bytes.fill(2);
  CHECK(old_flash_counts(old, &moved));
  moved = DeviceFlash{};
  CHECK(old_flash_counts(old, &moved));
}
