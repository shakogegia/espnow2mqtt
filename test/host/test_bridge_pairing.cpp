#include <cstdlib>

#include "bridge_rig.h"
#include "espnow2mqtt/device.h"

using namespace e2m;
using namespace rig;

namespace {

const std::string kStatus = "espnow2mqtt/bridge/state";
const std::string kCodeTopic = "espnow2mqtt/bridge/set/pairing_code";

Effects permit(Bridge& bridge, const char* on = "ON", uint64_t now = kNow) {
  return bridge.on_mqtt_message("espnow2mqtt/bridge/set/permit_join", on, now);
}

const LastPairing kNone;
const char* const kMac = "246f28a1b2c3";

std::string status(const char* permit, const char* code, const LastPairing& last) {
  return std::string(R"({"permit_join":")") + permit + R"(","pairing_code":")" + code +
         R"(","last_pairing":")" + last.text + R"(","pairing_result":")" + last.result +
         R"(","pairing_device":")" + last.device + R"(","pairing_error":")" + last.error +
         R"(","backup":"Off","backup_state":"off"})";
}

}  // namespace

TEST(pairing_gives_both_sides_the_same_key_and_saves_it) {
  Joiner joiner;
  Bridge bridge = bridge_with({});
  CHECK_EQ(payload_on(permit(bridge), kStatus), status("ON", "", kNone));
  Effects answered = receive(bridge, joiner.request());
  CHECK(answered.save.empty());
  REQUIRE_OK(joiner.accept(answered));

  joiner.device.peer_epoch = 0;
  Effects stale = describe(bridge, joiner.device);
  CHECK(stale.refused == Error::OtherEpoch);
  CHECK(stale.save.empty());
  Result<Answer> resync = opened(joiner.device, stale);
  REQUIRE_OK(resync);
  CHECK(resync->ack().resync);

  joiner.device.peer_epoch = resync->header.seq.epoch;
  Effects paired = describe(bridge, joiner.device);
  REQUIRE(!paired.save.empty());
  CHECK(paired.save[0].mac == joiner.device.mac);
  CHECK(paired.save[0].saved.key.bytes == joiner.device.key.bytes);
  CHECK_EQ(paired.save.back().saved.description, joiner.device.description);
  CHECK_EQ(payload_on(paired, kStatus), status("OFF", "", {"Paired Hall node (246f28a1b2c3)", "paired", kMac}));
  CHECK(payload_on(paired, kHallTopic) != "(nothing)");
  CHECK(opened(joiner.device, paired).ok());
  CHECK(receive(bridge, joiner.request()).refused == Error::PairingClosed);
}

TEST(pairing_answers_a_resent_request_with_the_same_key) {
  Joiner joiner;
  Bridge bridge = bridge_with({});
  permit(bridge);
  REQUIRE_OK(joiner.accept(receive(bridge, joiner.request())));
  const Key first = joiner.device.key;
  REQUIRE_OK(joiner.accept(receive(bridge, joiner.request(), kNow + 60000)));
  CHECK(joiner.device.key.bytes == first.bytes);
  CHECK_EQ(describe(bridge, joiner.device).save.size(), 2u);
}

TEST(pairing_needs_permission_and_a_strong_signal) {
  Joiner joiner;
  Bridge bridge = bridge_with({});
  CHECK(receive(bridge, joiner.request()).refused == Error::PairingClosed);
  permit(bridge);
  const RadioInfo weak{joiner.device.mac, -61};
  const Effects first = bridge.receive(joiner.request(), weak, kNow);
  CHECK(first.refused == Error::TooFarAway);
  CHECK(first.send.empty());
  CHECK(first.publish.empty());
  CHECK(bridge.receive(joiner.request(), weak, kNow + 3999).publish.empty());
  Effects far = bridge.receive(joiner.request(), weak, kNow + 4000);
  CHECK(far.refused == Error::TooFarAway);
  CHECK(far.send.empty());
  CHECK_EQ(payload_on(far, kStatus),
           status("ON", "",
                  {"Refused 246f28a1b2c3: too far away, hold it within a meter of the bridge",
                   "refused", kMac, "TooFarAway"}));
  CHECK(bridge.receive(joiner.request(), weak, kNow + 4500).publish.empty());
  const RadioInfo strong{joiner.device.mac, -60};
  CHECK(bridge.receive(joiner.request(), strong, kNow + 5000).send.size() == 1);

  permit(bridge, "OFF");
  CHECK(receive(bridge, joiner.request()).refused == Error::PairingClosed);
}

TEST(a_device_with_low_power_can_be_weaker_but_not_far_away) {
  Bridge bridge = bridge_with({});
  permit(bridge);
  Joiner joiner;
  Bytes request = joiner.request();
  mark_low_power(request, true);
  CHECK(bridge.receive(request, RadioInfo{joiner.device.mac, -76}, kNow).refused ==
        Error::TooFarAway);
  CHECK(bridge.receive(request, RadioInfo{joiner.device.mac, -75}, kNow).send.size() == 1);
  mark_low_power(request, false);
  CHECK(bridge.receive(request, RadioInfo{joiner.device.mac, -61}, kNow).refused ==
        Error::TooFarAway);
}

TEST(another_far_device_shows_after_the_first_one_has_gone) {
  Bridge bridge = bridge_with({});
  permit(bridge);
  Joiner first, second;
  second.device.mac = {1, 2, 3, 4, 5, 6};
  const auto ask = [&](Joiner& joiner, uint64_t ms) {
    const RadioInfo weak{joiner.device.mac, -80};
    return payload_on(bridge.receive(joiner.request(), weak, kNow + ms), kStatus);
  };
  ask(first, 0);
  ask(second, 1000);
  CHECK_EQ(ask(second, 5000), std::string("(nothing)"));
  CHECK(ask(second, 9000).find("010203040506: too far away") != std::string::npos);
}

// A device asks on every channel, and the bridge hears it on the ones next to its own, too, but
// weakly.
TEST(a_near_device_is_not_too_far_away_on_the_channels_next_to_the_bridge) {
  for (const uint8_t bridge_channel : {1, 6, 11, 13}) {
    for (uint64_t head_start = 0; head_start < 1600; head_start += 100) {
      Bridge bridge = bridge_with({});
      const Joiner joiner;
      DeviceConfig config;
      config.mac = joiner.device.mac;
      config.description = hall_node();
      config.listening = true;
      Result<DeviceSession> device = DeviceSession::boot(config, DeviceFlash{});
      REQUIRE_OK(device);
      REQUIRE(device->start_pairing().ok());
      int channel = 0;
      size_t answers = 0;
      for (uint64_t ms = 0; ms < 10000; ms += 10) {
        if (ms == head_start) permit(bridge, "ON", kNow + ms);
        const DeviceEffects step = device->tick(kNow + ms);
        if (step.channel) channel = *step.channel;
        const int off_by = std::abs(channel - bridge_channel);
        if (!step.send || off_by > 3) continue;
        const Effects heard = bridge.receive(
            step.send->bytes, RadioInfo{config.mac, -30 - 20 * off_by}, kNow + ms);
        answers += heard.send.size();
        CHECK(payload_on(heard, kStatus).find("refused") == std::string::npos);
      }
      CHECK(answers > 0);
    }
  }
}

TEST(pairing_says_that_a_device_has_another_version) {
  Joiner joiner;
  Bridge bridge = bridge_with({});
  Bytes request = joiner.request();
  request[2] = kProtocolVersion + 1;
  CHECK(receive(bridge, request).publish.empty());  // nobody wants to pair
  permit(bridge);
  CHECK(bridge.receive(request, RadioInfo{joiner.device.mac, -61}, kNow).publish.empty());

  Effects refused = receive(bridge, request);
  CHECK(refused.refused == Error::BadVersion);
  CHECK(refused.send.empty());
  CHECK_EQ(payload_on(refused, kStatus),
           status("ON", "",
                  {"Refused 246f28a1b2c3: it has another version of espnow2mqtt than the bridge, "
                   "update both",
                   "refused", kMac, "BadVersion"}));
  CHECK(receive(bridge, request, kNow + 500).publish.empty());

  // A paired device with an older version only sends reports
  Device other = other_device();
  Bytes report = other.report(Report{});
  report[2] = kProtocolVersion + 1;
  CHECK(receive(bridge, report, kNow + 5000).publish.empty());

  REQUIRE_OK(joiner.accept(receive(bridge, joiner.request())));
}

TEST(permit_join_ends_after_two_minutes) {
  Joiner joiner;
  Bridge bridge = bridge_with({});
  permit(bridge);
  REQUIRE_OK(joiner.accept(receive(bridge, joiner.request(), kNow + 119999)));
  CHECK(bridge.tick(kNow + 119999).publish.empty());
  CHECK_EQ(payload_on(bridge.tick(kNow + 120000), kStatus),
           status("OFF", "",
                  {"Device 246f28a1b2c3 did not finish. Try again, and check its pairing code if it has one",
                   "timeout", kMac}));
  CHECK(receive(bridge, joiner.request(), kNow + 120000).refused == Error::PairingClosed);
  CHECK(describe(bridge, joiner.device, kNow + 120000).refused == Error::UnknownDevice);
}

TEST(permit_join_says_when_no_device_asked) {
  Bridge bridge = bridge_with({});
  CHECK(permit(bridge).news == std::vector<std::string>{"Pairing is open for 2 minutes"});
  Effects ended = bridge.tick(kNow + 120000);
  CHECK_EQ(payload_on(ended, kStatus), status("OFF", "", {"No device asked to pair in time", "timeout"}));
  CHECK(ended.news ==
        (std::vector<std::string>{"No device asked to pair in time", "Pairing is closed"}));
  CHECK(permit(bridge, "OFF").news.empty());

  permit(bridge);
  CHECK_EQ(payload_on(permit(bridge, "OFF"), kStatus),
           status("OFF", "", {"Turned off before a device paired", "cancelled"}));
}

TEST(the_reason_of_a_refusal_stays_when_pairing_ends) {
  Joiner joiner;
  Bridge bridge = bridge_with({});
  const RadioInfo far{joiner.device.mac, -61};
  const LastPairing refused{
      "Refused 246f28a1b2c3: too far away, hold it within a meter of the bridge", "refused", kMac,
      "TooFarAway"};
  permit(bridge);
  bridge.receive(joiner.request(), far, kNow);
  CHECK_EQ(payload_on(bridge.tick(kNow + 120000), kStatus), status("OFF", "", refused));

  permit(bridge, "ON", kNow + 130000);
  bridge.receive(joiner.request(), far, kNow + 130000);
  bridge.receive(joiner.request(), far, kNow + 134000);
  CHECK_EQ(payload_on(permit(bridge, "OFF", kNow + 135000), kStatus), status("OFF", "", refused));

  permit(bridge, "ON", kNow + 140000);
  CHECK_EQ(payload_on(bridge.tick(kNow + 260000), kStatus),
           status("OFF", "", {"No device asked to pair in time", "timeout"}));
}

TEST(pairing_code_must_match_and_never_leaves_the_bridge) {
  Bridge bridge = bridge_with({});
  Effects typed = bridge.on_mqtt_message(kCodeTopic, "204816", kNow);
  CHECK_EQ(payload_on(typed, kStatus), status("OFF", "set", kNone));
  Effects all = permit(bridge);

  CodeJoiner wrong("204817");
  CHECK_ERROR(wrong.accept(receive(bridge, wrong.request())), Error::AuthFailed);
  CodeJoiner right("204816");
  right.device.mac = {1, 2, 3, 4, 5, 6};
  right.keys = *code_key_pair("204816", right.session, right.device.mac);
  CHECK(receive(bridge, right.request(), kNow + 4999).refused == Error::PairingBusy);
  REQUIRE_OK(right.accept(receive(bridge, right.request(), kNow + 5000)));
  Effects paired = describe(bridge, right.device, kNow + 5000);
  CHECK_EQ(payload_on(paired, kStatus), status("OFF", "", {"Paired Hall node (010203040506)", "paired", "010203040506"}));
  for (const Effects* effects : {&typed, &all, &paired}) {
    for (const Publish& p : effects->publish) {
      CHECK(p.payload.find("204816") == std::string::npos);
    }
  }

  CHECK(bridge.on_mqtt_message(kCodeTopic, std::string(33, 'x'), kNow).refused == Error::TooLarge);
}

TEST(a_new_code_makes_a_new_answer) {
  CodeJoiner joiner("204816");
  Bridge bridge = bridge_with({});
  bridge.on_mqtt_message(kCodeTopic, "204817", kNow);
  permit(bridge);
  CHECK_ERROR(joiner.accept(receive(bridge, joiner.request())), Error::AuthFailed);
  bridge.on_mqtt_message(kCodeTopic, "204816", kNow);
  CHECK(joiner.accept(receive(bridge, joiner.request())).ok());
}

TEST(an_old_device_can_not_use_a_code) {
  // Anybody can say that he is an old device, and could then try codes at home against the
  // answer. A long code can be as easy to guess as a short one.
  for (const char* code : {"204816", "0123456789abcdef", "0123456789abcdef0123456789abcdef"}) {
    Bridge bridge = bridge_with({});
    permit(bridge);
    Joiner joiner;
    joiner.code = code;
    bridge.on_mqtt_message(kCodeTopic, code, kNow);
    const Effects refused = receive(bridge, joiner.request());
    CHECK(refused.refused == Error::TooOldForCode);
    CHECK(refused.send.empty());
    CHECK_EQ(payload_on(refused, kStatus),
             status("ON", "set",
                    {"Refused 246f28a1b2c3: " + std::string(error_text(Error::TooOldForCode)),
                     "refused", kMac, "TooOldForCode"}));
  }
}

TEST(the_bridge_says_if_only_one_side_has_a_code) {
  Bridge bridge = bridge_with({});
  permit(bridge);
  CodeJoiner with_code("204816");
  Joiner same_device;  // it asks in both ways
  same_device.support = CodeSupport::HasCode;
  for (const Bytes& request : {with_code.request(), same_device.request()}) {
    const Effects refused = receive(bridge, request);
    CHECK(refused.refused == Error::NeedsCode);
    CHECK(refused.send.empty());
  }
  bridge.on_mqtt_message(kCodeTopic, "204816", kNow);
  const Effects ignored = receive(bridge, same_device.request());
  CHECK(!ignored.refused.has_value());
  CHECK(ignored.send.empty());
  CHECK(with_code.accept(receive(bridge, with_code.request())).ok());

  Bridge other = bridge_with({});
  Joiner without;
  without.support = CodeSupport::NoCode;
  other.on_mqtt_message(kCodeTopic, "0123456789abcdef", kNow);
  permit(other);
  const Effects refused = receive(other, without.request());
  CHECK(refused.refused == Error::HasNoCode);
  CHECK(refused.send.empty());
}

TEST(nobody_can_try_more_than_ten_codes_while_pairing_is_open) {
  Bridge bridge = bridge_with({});
  bridge.on_mqtt_message(kCodeTopic, "204816", kNow);
  permit(bridge);
  uint64_t now = kNow;
  for (int i = 0; i < 10; ++i) {
    CodeJoiner guess("00000" + std::to_string(i));
    const Effects answered = receive(bridge, guess.request(), now);
    CHECK_ERROR(guess.accept(answered), Error::AuthFailed);
    // The same request gets the same answer, and that is no other try
    const Effects again = receive(bridge, guess.request(), now + 1);
    REQUIRE(again.send.size() == 1);
    const Bytes payload = open_plain(answered.send[0].bytes)->payload;
    const Bytes same = open_plain(again.send[0].bytes)->payload;
    CHECK_EQ(same, payload);
    now += 5000;
  }
  CodeJoiner late("204816");
  const Effects closed = receive(bridge, late.request(), now);
  CHECK(closed.refused == Error::TooManyTries);
  CHECK(closed.send.empty());
  CHECK_EQ(payload_on(closed, kStatus),
           status("OFF", "", {"Refused 246f28a1b2c3: too many tries with a wrong code, start again",
                              "refused", kMac, "TooManyTries"}));

  bridge.on_mqtt_message(kCodeTopic, "204816", now);
  permit(bridge, "ON", now);
  CHECK(late.accept(receive(bridge, late.request(), now)).ok());
}

TEST(nobody_can_pair_with_the_address_of_a_paired_device) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  permit(bridge);
  Joiner stranger;  // it has the address, but not the key
  const Effects refused = receive(bridge, stranger.request());
  CHECK(refused.refused == Error::AlreadyPaired);
  CHECK(refused.send.empty());
  CHECK_EQ(payload_on(refused, kStatus),
           status("ON", "",
                  {"Refused 246f28a1b2c3: it is already paired, press its Forget device button first",
                   "refused", kMac, "AlreadyPaired"}));
  CHECK(describe(bridge, stranger.device).save.empty());
  CHECK_EQ(payload_on(receive(bridge, device.report(Report{{{1, 1.0f}}})), kState),
           std::string("1"));

  // The user can still let it in
  bridge.on_mqtt_message(command_topic(device.mac, kForgetKey), "PRESS", kNow);
  permit(bridge);
  REQUIRE_OK(stranger.accept(receive(bridge, stranger.request())));
  CHECK(!describe(bridge, stranger.device).save.empty());
}

TEST(a_device_that_never_heard_that_it_is_paired_can_try_again) {
  Joiner joiner;
  Bridge bridge = bridge_with({});
  permit(bridge);
  REQUIRE_OK(joiner.accept(receive(bridge, joiner.request())));
  CHECK_EQ(describe(bridge, joiner.device).save.size(), 2u);  // and all answers get lost

  permit(bridge);
  Joiner again;
  REQUIRE_OK(again.accept(receive(bridge, again.request())));
  CHECK_EQ(describe(bridge, again.device).save.size(), 1u);
  CHECK(!receive(bridge, again.device.report(Report{})).refused);

  // Now it knows, so the next one can only be somebody else
  permit(bridge);
  CHECK(receive(bridge, Joiner().request()).refused == Error::AlreadyPaired);
}

TEST(the_old_key_works_until_the_new_one_is_used) {
  Joiner joiner;
  Device before = joiner.device;
  Bridge bridge = ready_bridge(before);
  permit(bridge);
  // Only a device that has moved away can pair while the bridge knows it
  bridge.on_mqtt_message(owner_topic(before.mac), owner_text({{1, 2, 3, 4, 5, 6}, 1, 1}), kNow);
  // Anyone can send a PairReq with this MAC address.
  Joiner stranger;
  receive(bridge, stranger.request());
  Bytes last = before.report(Report{{{1, 1.0f}}});
  CHECK_EQ(payload_on(receive(bridge, last), kState), std::string("1"));
  bridge.on_mqtt_message(owner_topic(before.mac), owner_text({{1, 2, 3, 4, 5, 6}, 1, 1}), kNow);

  REQUIRE_OK(joiner.accept(receive(bridge, joiner.request(), kNow + 5000)));
  Bytes early = joiner.device.report(Report{{{1, 2.0f}}});
  CHECK(receive(bridge, early).refused == Error::Unsupported);
  CHECK(!receive(bridge, before.report(Report{})).refused.has_value());

  // The new key starts from nothing: a lower counter is fine, the old key is not.
  joiner.device.counter = 0;
  Description smaller = hall_node();
  smaller.entities.pop_back();
  joiner.device.set(smaller);
  Effects paired = describe(bridge, joiner.device, kNow + 5000);
  CHECK_EQ(paired.save.size(), 2u);
  CHECK(std::any_of(paired.publish.begin(), paired.publish.end(), [](const Publish& p) {
    return p.payload.find(R"("button":{"platform":"event"})") != std::string::npos;
  }));
  CHECK(receive(bridge, before.report(Report{})).refused == Error::AuthFailed);
}

TEST(a_new_key_may_not_read_what_the_old_one_could) {
  Joiner joiner;
  Bridge bridge = ready_bridge(joiner.device);
  bridge.on_mqtt_message(may_read_topic(joiner.device.mac),
                         mark_text(key_mark(joiner.device.key)) + " light.desk", kNow);
  const auto reads = [&](uint64_t now) {
    receive(bridge, joiner.device.hello({false, std::nullopt, {"light.desk"}}), now);
    bridge.on_mqtt_message("statestream/light/desk/state", "on", now);
    const Effects told =
        receive(bridge, joiner.device.hello({false, std::nullopt, {"light.desk"}}), now);
    REQUIRE(told.send.size() == 1);
    const Result<Packet> packet = open(joiner.device.key, told.send[0].bytes);
    REQUIRE_OK(packet);
    const Result<State> state = decode_state(packet->payload);
    REQUIRE_OK(state);
    CHECK(state->values == (std::vector<std::optional<std::string>>{
                               now == kNow ? std::optional<std::string>("on") : std::nullopt}));
  };
  reads(kNow);

  // It has moved away, so something can pair under its address
  bridge.on_mqtt_message(owner_topic(joiner.device.mac), owner_text({{1, 2, 3, 4, 5, 6}, 1, 1}),
                         kNow);
  permit(bridge);
  REQUIRE_OK(joiner.accept(receive(bridge, joiner.request(), kNow + 5000)));
  joiner.device.counter = 0;
  describe(bridge, joiner.device, kNow + 5000);
  reads(kNow + 5000);
}

TEST(a_new_device_waits_until_home_assistant_says_what_it_may_read) {
  const Hello ask{false, std::nullopt, {"light.desk"}};
  for (const bool are_told : {true, false}) {
    Device other = other_device();
    Bridge bridge = ready_bridge(other);
    if (are_told) {
      bridge.on_mqtt_message(may_read_topic(other.mac),
                             mark_text(key_mark(other.key)) + " light.desk", kNow);
    }
    receive(bridge, other.hello(ask));
    bridge.on_mqtt_message("statestream/light/desk/state", "on", kNow);

    permit(bridge);
    Joiner joiner;
    REQUIRE_OK(joiner.accept(receive(bridge, joiner.request())));
    describe(bridge, joiner.device, kNow);
    const Effects told = receive(bridge, joiner.device.hello(ask));
    REQUIRE(told.send.size() == 1);
    const Result<Packet> packet = open(joiner.device.key, told.send[0].bytes);
    REQUIRE_OK(packet);
    const Result<State> state = decode_state(packet->payload);
    REQUIRE_OK(state);
    CHECK((state->values.at(0) == std::nullopt) == are_told);
  }
}

TEST(one_candidate_at_a_time) {
  Joiner first;
  Joiner second;
  second.device.mac = {1, 2, 3, 4, 5, 6};
  Bridge bridge = bridge_with({});
  permit(bridge);
  REQUIRE_OK(first.accept(receive(bridge, first.request())));
  CHECK(receive(bridge, second.request(), kNow + 4999).refused == Error::PairingBusy);
  CHECK(second.accept(receive(bridge, second.request(), kNow + 5000)).ok());
  CHECK(describe(bridge, first.device, kNow + 5001).refused == Error::UnknownDevice);
}

TEST(a_full_bridge_takes_no_more_devices) {
  std::vector<Device> devices(kMaxDevices, hall_device());
  for (size_t i = 0; i < devices.size(); ++i) devices[i].mac[0] = static_cast<uint8_t>(100 + i);
  Bridge bridge = bridge_with(devices);
  permit(bridge);
  Joiner extra;
  CHECK(receive(bridge, extra.request()).refused == Error::TooManyDevices);
}

TEST(a_bridge_with_little_memory_refuses_what_would_not_fit) {
  size_t free = 100 * 1024;
  Device big = hall_device();
  Description many = hall_node();
  while (many.entities.size() < 60) {
    many.entities.push_back(many.entities[0]);
    many.entities.back().id = static_cast<uint8_t>(many.entities.size() + 100);
    many.entities.back().key = "more_" + std::to_string(many.entities.size());
  }
  Bridge bridge = ready_bridge(big);
  bridge.set_free_memory([&] { return free; });
  const Bytes small = big.description;
  big.set(many);
  const std::string topic = std::string("espnow2mqtt/") + kMac + "/diagnostics";

  // It keeps what it has, and says why it takes no more
  free = 36 * 1024;
  const Effects refused = describe(bridge, big);
  CHECK(refused.refused == Error::NoMemory);
  CHECK(refused.save.empty());
  CHECK(payload_on(refused, topic).find("too little free memory") != std::string::npos);
  const Bytes full = big.description;
  big.description = small;
  CHECK(!describe(bridge, big).refused);

  // There is still enough for a small device, but not for one more after that
  permit(bridge);
  Joiner extra;
  extra.device.mac[0] ^= 8;
  CHECK(!receive(bridge, extra.request()).refused);
  free = 20 * 1024;
  Joiner another;
  another.device.mac[0] ^= 4;
  permit(bridge);
  CHECK(receive(bridge, another.request()).refused == Error::NoMemory);

  // The one that it has can always change, if that takes no more memory
  CHECK(!describe(bridge, big).refused);
  free = 100 * 1024;
  big.description = full;
  CHECK(!describe(bridge, big).refused);
}

// Or it would restart again and again
TEST(a_bridge_starts_without_the_descriptions_that_do_not_fit) {
  Device device = hall_device();
  Bridge bridge(kBridge, kBridgeEpoch, kBooted);
  bridge.set_free_memory([] { return size_t{10 * 1024}; });
  bridge.restore({device.mac, {device.key, device.description}}, {});
  CHECK_EQ(bridge.device_count(), 1u);
  connect(bridge);
  CHECK(describe(bridge, device).refused == Error::NoMemory);
}

TEST(a_device_that_moved_to_another_bridge_makes_room) {
  std::vector<Device> devices(kMaxDevices, hall_device());
  for (size_t i = 0; i < devices.size(); ++i) devices[i].mac[0] = static_cast<uint8_t>(100 + i);
  Bridge bridge = bridge_with(devices);
  bridge.on_mqtt_message(owner_topic(devices[7].mac), owner_text({{1, 2, 3, 4, 5, 6}, 1, 1}), kNow);
  CHECK_EQ(bridge.device_count(), kMaxDevices - 1);
  permit(bridge);
  Joiner extra;
  REQUIRE_OK(extra.accept(receive(bridge, extra.request())));
  const Effects paired = describe(bridge, extra.device);
  CHECK(!paired.refused);
  CHECK(paired.erase == std::vector<Mac>{devices[7].mac});
  CHECK_EQ(bridge.device_count(), kMaxDevices);
}

TEST(a_refused_description_shows_up_as_the_pairing_result) {
  Joiner joiner;
  Bridge bridge = bridge_with({});
  permit(bridge);
  REQUIRE_OK(joiner.accept(receive(bridge, joiner.request())));
  Description reserved = hall_node();
  reserved.entities[0].key = "e2m_x";
  joiner.device.set(reserved);
  Effects effects = describe(bridge, joiner.device);
  CHECK(effects.refused == Error::ReservedKey);
  CHECK_EQ(payload_on(effects, kStatus),
           status("OFF", "",
                  {"Paired, but can't show its entities (246f28a1b2c3): a key can't start with e2m_",
                   "paired", kMac, "ReservedKey"}));
}

TEST(a_paired_device_says_why_its_new_description_is_refused) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  const std::string topic = std::string("espnow2mqtt/") + kMac + "/diagnostics";
  const Bytes good = device.description;

  // The kind is in front of the key and its length
  const std::string key = hall_node().entities[0].key;
  const auto at = std::search(device.description.begin(), device.description.end(), key.begin(), key.end());
  *(at - 2) = 200;
  Effects refused = describe(bridge, device);
  CHECK(refused.refused == Error::UnknownKind);
  CHECK(payload_on(refused, topic)
            .find("\"problem\":\"it has a kind of entity that this version of the bridge doesn't know, "
                  "update the bridge\"") != std::string::npos);
  // It tries again and again, and later messages say it too
  CHECK_EQ(payload_on(describe(bridge, device), topic), std::string("(nothing)"));
  CHECK(payload_on(describe(bridge, device, kNow + 61 * 1000), topic).find("problem") != std::string::npos);

  device.description = Bytes(4097, 1);
  CHECK(payload_on(describe(bridge, device, kNow + 62 * 1000), topic).find("\"it is too large\"") !=
        std::string::npos);

  // An extra that the bridge has to know, after a product and its build
  device.description = good;
  for (uint8_t byte : {1, 0x61, 9, 0, 0, 0, 0x80, 0, 0}) device.description.push_back(byte);
  CHECK(payload_on(describe(bridge, device, kNow + 63 * 1000), topic)
            .find("it has something that this version") != std::string::npos);

  // It got its old firmware back, and the bridge knows that one without a description
  device.description = good;
  const Effects back = receive(bridge, device.report(Report{}), kNow + 63 * 1000);
  CHECK(payload_on(back, topic) != "(nothing)");
  CHECK(payload_on(back, topic).find("problem") == std::string::npos);

  // Or a corrected one
  device.description = Bytes(4097, 1);
  CHECK(payload_on(describe(bridge, device, kNow + 63 * 1000), topic).find("problem") != std::string::npos);
  device.description = good;
  const Effects shown = describe(bridge, device, kNow + 63 * 1000);
  CHECK(!shown.refused);
  CHECK(payload_on(shown, topic) != "(nothing)");
  CHECK(payload_on(shown, topic).find("problem") == std::string::npos);
}
