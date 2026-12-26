#include "bridge_rig.h"
#include "espnow2mqtt/infrared.h"

using namespace rig;

namespace {

using Timings = std::vector<int32_t>;

const std::string kSet = "espnow2mqtt/246f28a1b2c3/set/led";
const std::string kHeard = "espnow2mqtt/246f28a1b2c3/event/eye";

// A device that sends and hears signals, and a bridge that knows it.
struct Remote {
  Device device = hall_device();
  Bridge bridge = bridge_with({device});

  Remote() {
    Description d;
    d.name = "Remote";
    d.entities = {make_entity(1, EntityKind::InfraredEmitter, "led", "LED"),
                  make_entity(2, EntityKind::InfraredReceiver, "eye", "Eye")};
    d.entities[0].entity_category = "config";  // and still not a setting
    device.set(d);
    describe(bridge, device);
    receive(bridge, device.report(Report{}));
  }

  std::optional<Error> send(const std::string& signal, uint64_t now = kNow) {
    return bridge.on_mqtt_message(kSet, signal, now).refused;
  }

  // What the device gets until nothing is left, one batch after the other.
  std::vector<std::vector<ReportItem>> batches(uint64_t now = kNow) {
    std::vector<std::vector<ReportItem>> out;
    std::optional<Seq> confirm;
    while (true) {
      Result<Answer> answer = opened(device, receive(bridge, device.hello({true, confirm, {}}), now));
      CHECK(answer.ok());
      if (!answer || answer->header.type != PacketType::Set) return out;
      Result<Set> set = decode_set(answer->payload);
      CHECK(set.ok());
      if (!set) return out;
      confirm = set->batch;
      out.push_back(set->items);
    }
  }
};

std::string signal_with(size_t timings) {
  std::string text = "38000";
  for (size_t i = 0; i < timings; ++i) text += i % 2 == 0 ? ",560" : ",-1690";
  return text;
}

}  // namespace

TEST(a_signal_has_two_bytes_for_most_timings) {
  const Result<Bytes> encoded = encode(Signal{38000, {9000, -4500, 100, -96000}});
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::hex("F0A802 A846 9423 64 80EE05"));
  const Result<Signal> decoded = decode_signal(*encoded);
  REQUIRE_OK(decoded);
  CHECK_EQ(decoded->frequency, 38000u);
  CHECK(decoded->timings == (Timings{9000, -4500, 100, -96000}));
}

TEST(a_signal_starts_with_light_and_alternates) {
  const Result<Bytes> encoded = encode(Signal{0, {0, -20, -5, 300, 0, 200, -100, -50, 7}});
  REQUIRE_OK(encoded);
  CHECK(decode_signal(*encoded)->timings == (Timings{500, -150, 7}));
}

TEST(what_is_no_signal_is_refused) {
  CHECK_ERROR(encode(Signal{38000, {}}), Error::BadValue);
  CHECK_ERROR(encode(Signal{38000, {-100}}), Error::BadValue);
  CHECK_ERROR(encode(Signal{38000, {kMaxSignalTime + 1}}), Error::BadValue);
  CHECK_ERROR(encode(Signal{38000, {kMaxSignalTime, 1}}), Error::BadValue);
  CHECK_ERROR(encode(Signal{38000, {INT32_MIN}}), Error::BadValue);
  CHECK_ERROR(encode(Signal{kMaxSignalFrequency + 1, {1}}), Error::BadValue);
  CHECK_ERROR(encode(Signal{38000, Timings(11000, 100)}), Error::BadValue);  // together too long
  Timings endless;
  for (int i = 0; i < 1000; ++i) endless.push_back(i % 2 == 0 ? 500 : -500);
  CHECK_ERROR(encode(Signal{38000, endless}), Error::TooLarge);
  CHECK_ERROR(decode_signal(check::hex("")), Error::Truncated);
  CHECK_ERROR(decode_signal(check::hex("00")), Error::BadValue);
  CHECK_ERROR(decode_signal(check::hex("00 00")), Error::BadValue);
  CHECK_ERROR(decode_signal(check::hex("00 80")), Error::BadValue);
  CHECK_ERROR(decode_signal(check::hex("00 FFFFFFFFFF")), Error::BadValue);
  CHECK_ERROR(decode_signal(check::hex("FFFFFF7F 05")), Error::BadValue);
}

TEST(the_bridge_reads_signals_of_home_assistant) {
  Remote remote;
  CHECK(!remote.send("38000,9000,-4500,560"));
  const auto batches = remote.batches();
  REQUIRE(batches.size() == 1 && batches[0].size() == 1);
  const std::optional<Signal> signal = signal_of(batches[0][0].value);
  REQUIRE(signal.has_value());
  CHECK_EQ(signal->frequency, 38000u);
  CHECK(signal->timings == (Timings{9000, -4500, 560}));
  for (const char* bad : {"", "38000", "38000,", "38000,x", "38000,5 ,6", "-1,5", "38000,5,", "38000;5",
                          "38000,99999999999", "{}"}) {
    CHECK(remote.send(bad) == Error::BadValue);
  }
  CHECK(remote.send(signal_with(2000)) == Error::TooLarge);
}

TEST(signals_never_replace_each_other) {
  Remote remote;
  remote.send("38000,1");
  remote.send("38000,1");
  remote.send("38000,2");
  const auto batches = remote.batches();
  REQUIRE(batches.size() == 1 && batches[0].size() == 3);
  CHECK(batches[0][0] == batches[0][1]);
  CHECK(signal_of(batches[0][2].value)->timings == Timings{2});
}

TEST(a_long_signal_arrives_in_several_batches) {
  Remote remote;
  CHECK(!remote.send(signal_with(583)));
  CHECK(!remote.send("38000,7"));
  PartAssembler assembler;
  std::vector<Signal> signals;
  const auto batches = remote.batches();
  CHECK_EQ(batches.size(), 6u);
  for (const auto& batch : batches) {
    for (const ReportItem& item : batch) {
      if (const auto whole = assembler.add(item.entity_id, std::get<Part>(item.value))) {
        signals.push_back(*signal_of(*whole));
      }
    }
  }
  REQUIRE(signals.size() == 2);
  CHECK_EQ(signals[0].timings.size(), 583u);
  CHECK(signals[1].timings == Timings{7});
}

TEST(only_so_many_signals_wait_and_not_for_long) {
  Remote remote;
  CHECK(!remote.send(signal_with(900)));
  CHECK(!remote.send(signal_with(900)));
  CHECK(remote.send(signal_with(300)) == Error::QueueFull);
  CHECK(remote.batches(kNow + 61 * 1000).empty());
  CHECK(!remote.send(signal_with(900), kNow + 61 * 1000));
}

TEST(home_assistant_hears_a_signal_once_all_of_it_is_there) {
  Remote remote;
  Timings timings;
  for (int i = 0; i < 300; ++i) timings.push_back(i % 2 == 0 ? 560 : -1690);
  const Result<std::vector<Part>> parts = split(*encode(Signal{0, timings}));
  REQUIRE_OK(parts);
  REQUIRE(parts->size() > 1);
  std::vector<std::string> heard;
  for (const Part& part : *parts) {
    const Effects effects = receive(remote.bridge, remote.device.report(Report{{{2, part}}}));
    for (const Publish& p : effects.publish) {
      if (p.topic != kHeard) continue;
      CHECK(!p.retain);
      heard.push_back(p.payload);
    }
  }
  REQUIRE(heard.size() == 1);
  CHECK_EQ(std::count(heard[0].begin(), heard[0].end(), ','), 299);
  CHECK(heard[0].rfind(R"({"timings":[560,-1690,560,)", 0) == 0);

  const Report with_frequency{{{2, Part{0, 1, *encode(Signal{38000, {5, -6}})}}}};
  CHECK_EQ(payload_on(receive(remote.bridge, remote.device.report(with_frequency)), kHeard),
           std::string(R"({"modulation":38000,"timings":[5,-6]})"));
  CHECK(receive(remote.bridge, remote.device.report(Report{{{2, Part{0, 1, {0}}}}})).refused ==
        Error::BadValue);
  // The last part alone
  CHECK(receive(remote.bridge, remote.device.report(Report{{{2, Part{1, 2, {0}}}}})).publish.empty());
}

TEST(without_mqtt_the_bridge_takes_no_signal) {
  Remote remote;
  remote.bridge.on_mqtt_disconnected();
  const Report first{{{2, Part{0, 2, {1, 2, 3}}}}};
  CHECK(receive(remote.bridge, remote.device.report(first)).refused == Error::Offline);
}
