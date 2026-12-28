#include <cmath>

#include "bridge_rig.h"
#include "espnow2mqtt/radio.h"

using namespace rig;

namespace {

using Timings = std::vector<int32_t>;

const std::string kSet = "espnow2mqtt/246f28a1b2c3/set/sender";
const std::string kHeard = "espnow2mqtt/246f28a1b2c3/event/ear";
const std::string kRadio = "espnow2mqtt/246f28a1b2c3/radio";
const std::string kDiscovery = "homeassistant/device/espnow2mqtt_246f28a1b2c3/config";

Description remote_description() {
  Description d;
  d.name = "Remote";
  d.entities = {make_entity(1, EntityKind::RadioTransmitter, "sender", "Sender"),
                make_entity(2, EntityKind::RadioReceiver, "ear", "Ear")};
  d.entities[0].range = Range{433920, 433920, 0};
  d.entities[0].entity_category = "config";  // and still not a setting
  d.entities[0].icon = "mdi:remote";
  return d;
}

// A device that sends and hears radio signals, and a bridge that knows it.
struct Remote {
  Device device = hall_device();
  Bridge bridge = bridge_with({device});
  std::vector<Publish> announced;

  Remote() {
    announced = describe(remote_description());
    receive(bridge, device.report(Report{}));
  }

  std::vector<Publish> describe(const Description& d) {
    device.set(d);
    return rig::describe(bridge, device).publish;
  }

  std::optional<Error> send(const std::string& signal, uint64_t now = kNow) {
    return bridge.on_mqtt_message(kSet, signal, now).refused;
  }

  std::vector<ReportItem> commands(uint64_t now = kNow) {
    Result<Answer> answer =
        opened(device, receive(bridge, device.hello({true, std::nullopt, {}}), now));
    if (!answer || answer->header.type != PacketType::Set) return {};
    Result<Set> set = decode_set(answer->payload);
    return set ? set->items : std::vector<ReportItem>{};
  }
};

// A socket's code: 24 bits and the pause that starts it.
Timings code_of(uint32_t code, int32_t unit = 350) {
  Timings timings{unit, -31 * unit};
  for (int bit = 23; bit >= 0; --bit) {
    const bool one = code >> bit & 1;
    timings.push_back(one ? 3 * unit : unit);
    timings.push_back(one ? -unit : -3 * unit);
  }
  return timings;
}

RadioSignal heard(Timings timings) { return {433920000, Modulation::OnOff, 1, std::move(timings)}; }

}  // namespace

TEST(a_radio_signal_has_its_repeats_as_a_number) {
  const Result<Bytes> encoded =
      encode(RadioSignal{433920000, Modulation::OnOff, 10, {350, -10850, 1050, -350}});
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::hex("00 0A 80B0F4CE01 DE02 E254 9A08 DE02"));
  const Result<RadioSignal> decoded = decode_radio_signal(*encoded);
  REQUIRE_OK(decoded);
  CHECK_EQ(decoded->frequency, 433920000u);
  CHECK_EQ(decoded->times, 10);
  CHECK(decoded->timings == (Timings{350, -10850, 1050, -350}));
  const Result<Bytes> highest = encode(RadioSignal{UINT32_MAX, Modulation::OnOff, 255, {1}});
  REQUIRE_OK(highest);
  const Result<RadioSignal> back = decode_radio_signal(*highest);
  REQUIRE_OK(back);
  CHECK_EQ(back->frequency, UINT32_MAX);
}

TEST(what_is_no_radio_signal_is_refused) {
  CHECK_ERROR(encode(RadioSignal{1, Modulation::OnOff, 0, {1}}), Error::BadValue);
  CHECK_ERROR(encode(RadioSignal{1, static_cast<Modulation>(1), 1, {1}}), Error::BadValue);
  CHECK_ERROR(encode(RadioSignal{1, Modulation::OnOff, 1, {}}), Error::BadValue);
  CHECK_ERROR(encode(RadioSignal{1, Modulation::OnOff, 1, {-5}}), Error::BadValue);
  Timings endless;
  for (int i = 0; i < 1000; ++i) endless.push_back(i % 2 == 0 ? 500 : -500);
  CHECK_ERROR(encode(RadioSignal{1, Modulation::OnOff, 1, endless}), Error::TooLarge);
  CHECK_ERROR(decode_radio_signal(check::hex("")), Error::Truncated);
  CHECK_ERROR(decode_radio_signal(check::hex("00")), Error::Truncated);
  CHECK_ERROR(decode_radio_signal(check::hex("00 01 80")), Error::Truncated);
  CHECK_ERROR(decode_radio_signal(check::hex("00 01 05")), Error::BadValue);
  CHECK_ERROR(decode_radio_signal(check::hex("00 00 05 05")), Error::BadValue);
  CHECK_ERROR(decode_radio_signal(check::hex("01 01 05 05")), Error::BadValue);
  CHECK_ERROR(decode_radio_signal(check::hex("00 01 FFFFFFFF1F 05")), Error::BadValue);
  CHECK(!radio_signal_of(true));
  CHECK(!radio_signal_of(Part{0, 2, check::hex("00 01 05 05")}));
  CHECK(radio_signal_of(Part{0, 1, check::hex("00 01 05 05")}));
}

TEST(a_radio_has_a_range_that_makes_sense_or_none) {
  Description d = remote_description();
  CHECK(encode(d).ok());
  for (const Range& range : {Range{300000, 928000, 0}, Range{868350, 868350, 0}}) {
    d.entities[0].range = range;
    const Result<Bytes> encoded = encode(d);
    REQUIRE_OK(encoded);
    CHECK(*decode_description(*encoded) == d);
  }
  for (const Range& range : {Range{0, 433920, 0}, Range{433920, 315000, 0}, Range{1, 4300000, 0},
                             Range{NAN, NAN, 0}, Range{-1, 1, 0}}) {
    d.entities[0].range = range;
    CHECK_ERROR(encode(d), Error::MissingRange);
  }
}

TEST(home_assistant_gets_the_radios_in_a_message_of_their_own) {
  Remote remote;
  std::string discovery, radio;
  for (const Publish& p : remote.announced) {
    if (p.topic == kDiscovery) discovery = p.payload;
    if (p.topic != kRadio) continue;
    CHECK(p.retain);
    radio = p.payload;
  }
  CHECK(!discovery.empty());
  // Home Assistant's MQTT integration would refuse the whole device
  CHECK_EQ(discovery.find("radio_frequency"), std::string::npos);
  CHECK_EQ(discovery.find("sender"), std::string::npos);
  CHECK_EQ(radio, std::string(
      R"({"sender":{"platform":"radio_frequency","name":"Sender",)"
      R"("unique_id":"espnow2mqtt_246f28a1b2c3_sender",)"
      R"("command_topic":"espnow2mqtt/246f28a1b2c3/set/sender","schema":"transmitter",)"
      R"("min_frequency":433920000,"max_frequency":433920000,)"
      R"("entity_category":"config","icon":"mdi:remote"},)"
      R"("ear":{"platform":"radio_frequency","name":"Ear",)"
      R"("unique_id":"espnow2mqtt_246f28a1b2c3_ear",)"
      R"("state_topic":"espnow2mqtt/246f28a1b2c3/event/ear","schema":"receiver"}})"));

  // New firmware without them
  Description other;
  other.name = "Remote";
  other.entities = {make_entity(1, EntityKind::Button, "sender", "Sender")};
  bool cleared = false;
  for (const Publish& p : remote.describe(other)) {
    if (p.topic == kRadio) cleared = p.payload.empty() && p.retain;
  }
  CHECK(cleared);
}

TEST(the_bridge_reads_radio_signals_of_home_assistant) {
  Remote remote;
  CHECK(!remote.send("OOK,433920000,5,350,-10850,1050,-350"));
  CHECK(!remote.send("OOK,433920000,1,350"));
  const std::vector<ReportItem> items = remote.commands();
  REQUIRE(items.size() == 2);
  const std::optional<RadioSignal> signal = radio_signal_of(items[0].value);
  REQUIRE(signal.has_value());
  CHECK_EQ(signal->frequency, 433920000u);
  CHECK_EQ(signal->times, 5);
  CHECK(signal->timings == (Timings{350, -10850, 1050, -350}));
  for (const char* bad :
       {"", "OOK", "OOK,", "OOK,433920000", "OOK,433920000,1", "OOK,433920000,1,", "OOK,433920000,0,5",
        "OOK,433920000,256,5", "OOK,0,1,5", "OOK,-1,1,5", "OOK,4294967296,1,5", "FSK,433920000,1,5",
        "ook,433920000,1,5", "433920000,1,5", "OOK,433920000,1,5,x", "OOK,433920000,1,5 ,6", "OOK,433920000,1,-5"}) {
    CHECK(remote.send(bad) == Error::BadValue);
  }
}

TEST(a_radio_signal_that_waits_is_forgotten_soon) {
  Remote remote;
  CHECK(!remote.send("OOK,433920000,1,350"));
  CHECK(remote.commands(kNow + 61 * 1000).empty());  // nobody wants a blind to move later
}

TEST(home_assistant_hears_a_radio_signal) {
  Remote remote;
  const Report known{{{2, Part{0, 1, *encode(heard({350, -1050, 350}))}}}};
  CHECK_EQ(payload_on(receive(remote.bridge, remote.device.report(known)), kHeard),
           std::string(R"({"frequency":433920000,"modulation":"OOK","timings":[350,-1050,350]})"));
  const Report unknown{{{2, Part{0, 1, *encode(RadioSignal{0, Modulation::OnOff, 1, {5}})}}}};
  CHECK_EQ(payload_on(receive(remote.bridge, remote.device.report(unknown)), kHeard),
           std::string(R"({"modulation":"OOK","timings":[5]})"));
  CHECK(receive(remote.bridge, remote.device.report(Report{{{2, Part{0, 1, {0}}}}})).refused ==
        Error::BadValue);
}

TEST(one_press_of_a_remote_counts_once) {
  RadioFilter filter;
  uint64_t now = 5000;
  int passed = 0;
  for (int i = 0; i < 40; ++i, now += 45) {  // held for almost two seconds
    Timings timings = code_of(0x5A5A5A, 345 + i % 3 * 5);
    if (i % 2) timings.back() -= 9000;  // the pause that the receiver saw behind it
    passed += filter.passes(heard(timings), 1, now);
  }
  CHECK_EQ(passed, 1);
  CHECK(filter.passes(heard(code_of(0x5A5A5B)), 1, now));  // another button right after it
  now += kRadioSilenceMs + 45;
  CHECK(filter.passes(heard(code_of(0x5A5A5B)), 1, now));  // pressed again
}

TEST(noise_leaves_room_for_the_rest) {
  RadioFilter filter;
  uint64_t now = 5000;
  CHECK(!filter.passes(heard({350, -200, 90, -4000, 60}), 1, now));
  size_t parts = 0;
  uint32_t code = 1;
  for (int i = 0; i < 1000; ++i, now += 10) {  // ten seconds of it, always something else
    code = code * 1103515245 + 12345;
    if (filter.passes(heard(code_of(code >> 4)), 3, now)) parts += 3;
  }
  CHECK(parts >= kRadioBurstParts);
  CHECK(parts <= kRadioBurstParts + 10000 / kRadioPartEveryMs);
  now += kRadioBurstParts * kRadioPartEveryMs;
  CHECK(filter.passes(heard(code_of(7)), 10, now));
}
