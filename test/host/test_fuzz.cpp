// Feeds mutated bytes to every decoder, and mutated payloads under a valid seal
// to a Bridge and a DeviceSession. The sanitizers catch the memory errors. The
// runs are the same every time. E2M_FUZZ_ROUNDS makes them longer.

#include <cstdlib>
#include <utility>

#include "bridge_rig.h"
#include "check.h"
#include "espnow2mqtt/backup.h"
#include "espnow2mqtt/date_time.h"
#include "espnow2mqtt/device.h"
#include "espnow2mqtt/firmware.h"
#include "espnow2mqtt/infrared.h"
#include "espnow2mqtt/links.h"
#include "espnow2mqtt/pairing.h"
#include "espnow2mqtt/radio.h"
#include "usb_computer.h"

using namespace rig;

namespace {

size_t rounds(size_t normal) {
  const char* wanted = std::getenv("E2M_FUZZ_ROUNDS");
  return wanted ? std::strtoull(wanted, nullptr, 10) : normal;
}

class Mutator {
 public:
  explicit Mutator(std::vector<Bytes> corpus) : corpus_(std::move(corpus)) {}

  Bytes next() {
    Bytes bytes = corpus_[below(corpus_.size())];
    for (uint32_t n = 1 + below(4); n > 0; --n) mutate(bytes);
    return bytes;
  }

  // Accepted input goes further than its parent, so later rounds start there.
  void keep(const Bytes& accepted) {
    if (corpus_.size() < 500) corpus_.push_back(accepted);
  }

  uint32_t below(size_t n) {
    state_ ^= state_ << 13;
    state_ ^= state_ >> 7;
    state_ ^= state_ << 17;
    return static_cast<uint32_t>(state_ % n);
  }

 private:
  void mutate(Bytes& b) {
    static constexpr uint8_t kEdges[] = {0,    1,    2,    0x1f, 0x20, 0x22,
                                         0x5c, 0x7f, 0x80, 0xc3, 0xfe, 0xff};
    const size_t at = b.empty() ? 0 : below(b.size());
    const auto here = b.begin() + static_cast<std::ptrdiff_t>(at);
    switch (b.empty() ? 1 : below(6)) {
      case 0: b[at] ^= static_cast<uint8_t>(1u << below(8)); break;
      case 1: b.insert(here, static_cast<uint8_t>(below(256))); break;
      case 2: b.erase(here); break;
      case 3: b[at] = kEdges[below(sizeof kEdges)]; break;
      case 4: b.resize(at); break;
      case 5: {
        const Bytes tail(here, b.end());
        if (b.size() < 600) b.insert(b.end(), tail.begin(), tail.end());
        break;
      }
    }
  }

  std::vector<Bytes> corpus_;
  uint64_t state_ = 0x9E3779B97F4A7C15ull;
};

template <class T>
Bytes bytes_of(const Result<T>& encoded) {
  CHECK(encoded.ok());
  if constexpr (std::is_same_v<T, Bytes>) return encoded ? *encoded : Bytes();
  return {};
}
Bytes bytes_of(const Bytes& encoded) { return encoded; }

// Whatever a decoder accepts can be encoded, and means the same afterwards.
template <class Decode>
void fuzz(const char* name, std::vector<Bytes> corpus, Decode decode,
          size_t max_size = kMaxSealedPayload) {
  Mutator mutator(std::move(corpus));
  size_t accepted = 0;
  for (size_t i = rounds(20000); i > 0; --i) {
    const Bytes input = mutator.next();
    if (input.size() > max_size) continue;
    auto decoded = decode(ByteView(input));
    if (!decoded) continue;
    ++accepted;
    mutator.keep(input);
    const Bytes once = bytes_of(encode(*decoded));
    auto again = decode(ByteView(once));
    if (!again || bytes_of(encode(*again)) != once) {
      check::fail(__FILE__, __LINE__, std::string(name) + " changed " + check::show(input));
      return;
    }
  }
  if (accepted < rounds(20000) / 200) {
    check::fail(__FILE__, __LINE__, std::string(name) + " accepted almost nothing");
  }
}

// One entity of every kind, so that all commands and options are decoded.
Description every_kind() {
  Description d;
  d.name = "Fuzz \"node\"";
  d.model = "M";
  for (uint8_t kind = 1; kind <= 33; ++kind) {
    d.entities.push_back(make_entity(kind, static_cast<EntityKind>(kind),
                                     "k" + std::to_string(kind), "K"));
    Entity& e = d.entities.back();
    if (e.kind == EntityKind::Event || e.kind == EntityKind::Select) e.options = {"a", "b\"c"};
    if (e.kind == EntityKind::Number) e.range = Range{0, 100, 0.5f};
    if (e.kind == EntityKind::AlarmPanel) e.options = {"arm_away", "code"};
    if (e.kind == EntityKind::Presence) e.range = Range{0, 600, 0};
    if (e.kind == EntityKind::Action) e.options = {"line:string", "seconds:int"};
    if (e.kind == EntityKind::RadioTransmitter) e.range = Range{300000, 928000, 0};
    if (e.kind == EntityKind::Light) {
      e.range = Range{153, 500, 1};
      e.attributes = {{Attr::Brightness}, {Attr::ColorTemp}, {Attr::Color}, {Attr::Effect, {"a", "b\"c"}}};
    }
    if (e.kind == EntityKind::Cover) e.attributes = {{Attr::Position}, {Attr::Tilt}, {Attr::Motion}};
    if (e.kind == EntityKind::Fan) {
      e.range = Range{1, 3, 1};
      e.attributes = {{Attr::Speed}, {Attr::Preset, {"a", "b\"c"}}};
    }
    if (e.kind == EntityKind::Siren) e.attributes = {{Attr::Tone, {"a", "b\"c"}}, {Attr::Volume}, {Attr::Duration}};
    if (e.kind == EntityKind::Vacuum) e.attributes = {{Attr::Task, {"start", "locate"}}, {Attr::FanMode, {"a", "b\"c"}}};
    if (e.kind == EntityKind::LawnMower) e.attributes = {{Attr::Task, {"start", "dock"}}};
    if (e.kind == EntityKind::WaterHeater) {
      e.range = Range{30, 70, 1};
      e.attributes = {{Attr::On}, {Attr::Mode, {"off", "eco"}}, {Attr::TargetTemperature}};
    }
    if (e.kind == EntityKind::Humidifier) {
      e.range = Range{30, 80, 1};
      e.attributes = {{Attr::TargetHumidity}, {Attr::CurrentHumidity}, {Attr::Mode, {"a", "b\"c"}}, {Attr::Action}};
    }
    if (e.kind == EntityKind::Climate) {
      e.range = Range{5, 30, 0.5f};
      e.attributes = {{Attr::Mode, {"off", "heat"}}, {Attr::TargetTemperature}, {Attr::FanMode, {"b\"c"}}};
    }
  }
  return d;
}

const Ack kAck{7, true};

std::vector<Bytes> bridge_payloads() {
  return {encode(kAck), encode(State{kAck, {"on", std::nullopt, "21.5"}}),
          *encode(Set{kAck, Seq{1, 2}, {{5, 2.5f}, {6, true}, {7, EnumIndex{1}}}}),
          *encode(Set{kAck, Seq{1, 3}, {{9, Attributes{{Attr::On, 1}, {Attr::Brightness, 9}}}}})};
}

std::vector<Bytes> device_payloads() {
  return {*encode(Report{{{1, 21.5f}, {2, EnumIndex{1}}}}),
          *encode(Report{{{9, Attributes{{Attr::On, 1}, {Attr::Color, 0xFF8000}, {Attr::Effect, 1}}},
                         {14, Attributes{{Attr::Mode, 1}, {Attr::TargetTemperature, 21.5f}}}}}),
          *encode(Report{{{17, Attributes{{Attr::On, 1}, {Attr::Tone, 1}, {Attr::Volume, 40}}}}}),
          *encode(Report{{{16, std::string("04-A2-B3")}}}),
          *encode(Hello{true, Seq{1, 2}, {"light.desk", "sensor.a#unit"}}),
          *encode(Hello{true, {}, {"light.desk"}, {{{1, 2, 3, 4, 5, 6}, -61}}}),
          *encode(Piece{30, 1, 500, 200, Bytes(100, 7)}),
          *encode(Call{"light.toggle", "light.desk", "{\"a\":1}"})};
}

// Enough to notice a string that was not escaped: quotes in pairs, brackets
// closed, no raw control characters.
bool looks_like_json(const std::string& s) {
  bool quoted = false;
  int depth = 0;
  for (size_t i = 0; i < s.size(); ++i) {
    const char c = s[i];
    if (static_cast<unsigned char>(c) < 0x20) return false;
    if (quoted && c == '\\') {
      ++i;
    } else if (c == '"') {
      quoted = !quoted;
    } else if (!quoted) {
      depth += c == '{' || c == '[';
      depth -= c == '}' || c == ']';
      if (depth < 0) return false;
    }
  }
  return !quoted && depth == 0;
}

}  // namespace

TEST(fuzz_report) { fuzz("report", device_payloads(), decode_report); }
TEST(fuzz_hello) { fuzz("hello", device_payloads(), decode_hello); }
TEST(fuzz_call) { fuzz("call", device_payloads(), decode_call); }
TEST(fuzz_piece) { fuzz("piece", device_payloads(), decode_piece); }
TEST(fuzz_ack) { fuzz("ack", bridge_payloads(), decode_ack); }
TEST(fuzz_state) { fuzz("state", bridge_payloads(), decode_state); }
TEST(fuzz_set) { fuzz("set", bridge_payloads(), decode_set); }


TEST(fuzz_updates) {
  fuzz("fetch",
       {encode(Fetch{FetchStep::Data, 7, 4000, 5, kAllWays}), encode(Fetch{FetchStep::Done, 7, 99})},
       decode_fetch);
  fuzz("block", {encode(Block{kAck, 200, Bytes(200, 7)}), encode(Block{kAck, 0, {}})}, decode_block);
  Manifest manifest;
  manifest.product = "hall_node";
  manifest.version = "1.2.0";
  manifest.build = 7;
  manifest.size = 400000;
  fuzz("manifest", {*encode(manifest)}, decode_manifest);
}

TEST(fuzz_infrared) {
  fuzz("signal", {*encode(Signal{38000, {9000, -4500, 560, -560, 560, -1690, 560}}),
                  *encode(Signal{0, {1000000, -1000000, 1}})},
       decode_signal);
}

TEST(fuzz_radio) {
  fuzz("radio signal", {*encode(RadioSignal{433920000, Modulation::OnOff, 10, {350, -10850, 1050, -350, 350}}),
                        *encode(RadioSignal{0, Modulation::OnOff, 255, {1000000, -1000000, 1}})},
       decode_radio_signal);
}

TEST(fuzz_description) {
  const Description all = every_kind();
  fuzz("description", {*encode(all), *encode(hall_node())}, decode_description,
       kMaxStoredDescription);
}

TEST(fuzz_pairing_payloads) {
  PairResp response{};
  response.device[3] = 1;
  fuzz("pairing response", {encode(response)}, decode_pair_resp);
  fuzz("answer with a code", {encode(CodePairResp{})}, decode_code_pair_resp);
  Mutator mutator({Bytes(32, 5), Bytes(48, 5)});
  for (size_t i = rounds(5000); i > 0; --i) {
    const Bytes payload = mutator.next();
    (void)decode_pair_req(payload);
    (void)decode_code_pair_req(payload);
  }
}

TEST(fuzz_frames) {
  const Header header{PacketType::Report, kBridge, Seq{1, 2}, 3, 4, 2};
  Header plain = header;
  plain.type = PacketType::PairReq;
  const Key key{{1, 2, 3}};
  const Bytes sealed = *seal(key, header, device_payloads()[0]);
  Mutator mutator({sealed, *frame_plain(plain, Bytes(32, 5))});
  for (size_t i = rounds(5000); i > 0; --i) {
    const Bytes frame = mutator.next();
    (void)peek_header(frame);
    (void)open_plain(frame);
    Result<Packet> opened = open(key, frame);
    // The ttl is the only byte that a relay may change.
    if (opened && frame != sealed) {
      Bytes same = frame;
      REQUIRE(same.size() == sealed.size());
      same[24] = sealed[24];
      CHECK_EQ(same, sealed);
    }
  }
}

TEST(fuzz_describe_parts) {
  const Bytes encoded = *encode(every_kind());
  Mutator mutator(*split_description(encoded));
  DescribeAssembler assembler;
  for (size_t i = rounds(20000); i > 0; --i) {
    Result<std::optional<Bytes>> whole =
        assembler.add(static_cast<uint16_t>(mutator.below(2)), mutator.next());
    if (whole && *whole) CHECK(whole->value().size() <= kMaxStoredDescription);
  }
}

TEST(fuzz_mqtt_messages) {
  const std::vector<Entity> entities = every_kind().entities;
  Mutator topics({check::text("espnow2mqtt/246f28a1b2c3/relay/set"),
                  check::text("statestream/light/a/brightness")});
  Mutator payloads({check::text("\"a\\u00e9\\ud83d\\ude00\\n\""), check::text("21.5"),
                    check::text("ON"), check::text("null")});
  StateCache cache;
  cache.ask({"light.a#brightness", "light.a"});
  for (size_t i = rounds(20000); i > 0; --i) {
    const Bytes topic = topics.next();
    const Bytes payload = payloads.next();
    const std::string_view text(reinterpret_cast<const char*>(payload.data()), payload.size());
    (void)parse_command_topic({reinterpret_cast<const char*>(topic.data()), topic.size()});
    const Entity& entity = entities[payloads.below(entities.size())];
    if (Result<Value> value = parse_command(entity, text); value) {
      Description one;
      one.name = "x";
      one.entities = {entity};
      CHECK(check_item(one, ReportItem{entity.id, *value}).ok());
    }
    cache.update(i % 2 == 0 ? "statestream/light/a/brightness" : "statestream/light/a/state",
                 text);
    const StateCache::Answer answer = cache.ask({"light.a#brightness", "light.a"});
    for (const auto& value : answer.values) {
      // What the cache keeps has to fit into a State packet.
      if (value) CHECK(decode_state(encode(State{{}, {value}}))->values.at(0) == value);
    }
  }
}

// What a text says stays the same when it is written again.
TEST(fuzz_texts_on_the_broker) {
  const Mac mac = hall_device().mac;
  const BackupKey key = {1, 2, 3};
  const std::string backup = *seal_backup(key, Backup{kBridge, 7, {{mac, {{4}}}, {kBridge, {{5}}}}});
  Mutator mutator({check::text("2026-12-25T07:30:00Z"), check::text("2026-02-28T23:59:59.75+05:30"),
                   check::text("07:30"), check::text("2026-12-25"),
                   check::text(claim_text({mac, true})), check::text(owner_text({mac, 7, 1234567})),
                   check::text(mark_text(7)), check::text(reachable_text(Reachable::Gone)),
                   check::text(backup), check::text(block_topic("hall_node", 7, 12))});
  size_t used = 0;
  for (size_t i = rounds(20000); i > 0; --i) {
    const Bytes bytes = mutator.next();
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    for (const EntityKind kind : {EntityKind::Date, EntityKind::Time, EntityKind::DateTime}) {
      if (std::optional<std::string> written = date_time_text(kind, text)) {
        CHECK(date_time_text(kind, *written) == written);
        mutator.keep(bytes);
        ++used;
      }
    }
    if (std::optional<int64_t> moment = parse_moment(text)) {
      CHECK(parse_moment(moment_text(*moment)) == moment);
    }
    if (std::optional<Claim> claim = parse_claim(text)) {
      CHECK_EQ(claim_text(*parse_claim(claim_text(*claim))), claim_text(*claim));
    }
    if (std::optional<Owner> owner = parse_owner(text)) {
      CHECK_EQ(owner_text(*parse_owner(owner_text(*owner))), owner_text(*owner));
    }
    if (std::optional<uint64_t> mark = parse_mark(text)) CHECK(parse_mark(mark_text(*mark)) == mark);
    if (std::optional<FirmwareTopic> topic = parse_firmware_topic(text); topic && topic->build) {
      const std::string written = block_topic(topic->product, *topic->build, topic->index);
      CHECK(parse_firmware_topic(written)->index == topic->index);
    }
    (void)parse_reachable(text);
    (void)parse_backup_key(text);
    // A backup that somebody changed never opens
    if (text != backup) CHECK(!open_backup(key, text).ok());
  }
  CHECK(used > rounds(20000) / 100);
}

// Anybody on the broker can send anything on every topic that the bridge reads.
TEST(fuzz_bridge_with_any_mqtt_message) {
  Device device = hall_device();
  device.set(every_kind());
  const Mac& mac = device.mac;
  const std::string node = "espnow2mqtt/246f28a1b2c3/";
  std::vector<Bytes> topics;
  for (const char* part : {kAvailabilityPart, kStatePart, kPermitJoinPart, kPairingCodePart, kLedPart,
                           kBackupPart, kLinksPart, kTimePart, kClaimPart}) {
    topics.push_back(check::text(BridgeId(kBridge).topic(part)));
  }
  for (const std::string& topic :
       {owner_topic(mac), reachable_topic(mac), manifest_topic("m"), block_topic("m", 7, 0),
        node + "k6/set", node + "k6/state", node + "k9/set", node + "unpair/set",
        std::string("statestream/light/a/state")}) {
    topics.push_back(check::text(topic));
  }
  std::vector<Bytes> payloads = {
      check::text("ON"), check::text("offline"), check::text("1766800000"), check::text("12345678"),
      check::text("{\"state\":\"ON\",\"brightness\":9}"), check::text(claim_text({mac, true})),
      check::text(owner_text({kBridge, 1, key_mark(device.key)})), Bytes(2000, 7),
      check::text(links_text({{mac, key_mark(device.key), "k1", "above 5", mac, "k6", kToggle}}))};
  Mutator any_topic(topics), any_payload(payloads);
  Bridge bridge = ready_bridge(device);
  uint64_t now = kNow;
  for (size_t i = rounds(20000); i > 0; --i) {
    const Bytes topic = any_topic.below(4) ? topics[any_topic.below(topics.size())] : any_topic.next();
    const Bytes payload =
        any_payload.below(3) ? any_payload.next() : payloads[any_payload.below(payloads.size())];
    bridge.on_mqtt_message({reinterpret_cast<const char*>(topic.data()), topic.size()},
                           {reinterpret_cast<const char*>(payload.data()), payload.size()}, now);
    now += any_topic.below(3) * 100;
    bridge.tick(now);
    if (i % 5 == 0) receive(bridge, device.report(Report{{{1, static_cast<float>(i % 90)}}}), now);
    if (i % 100 != 0) continue;
    bridge.on_mqtt_disconnected();
    connect(bridge, now += 10000);
    // It still works, for a device that is still its own
    bridge.on_mqtt_message(owner_topic(mac), owner_text({kBridge, 9999, key_mark(device.key)}), now);
    CHECK(bridge.has_name());
    if (i % 1000 == 0) bridge = ready_bridge(device), device.epoch += 1, now = kNow;
  }
}

// Whatever comes through the cable, the next session works.
TEST(fuzz_usb_cable) {
  uint64_t now = 1000;
  std::vector<Bytes> frames = {check::Computer::open(7)};
  for (const char* content : {"01 01 07 00 00 00", "03 07 00 00 00 00 00 00 00 05 00 00 00 03 01 00 61 62",
                              "04 07 00 00 00 00 00 00 00 01", "05 07 00 00 00", "03 07 00 00 00 ff ff ff ff"}) {
    frames.push_back(check::hex(content));
  }
  Mutator mutator(frames);
  UsbLink link;
  size_t opened = 0;
  for (size_t i = rounds(20000); i > 0; --i) {
    const Bytes content = mutator.next();
    // Mostly with the right CRC, so that the content matters
    const Bytes bytes = i % 4 ? usb_frame(content) : content;
    for (const UsbLink::Event& event : link.receive(bytes, now)) {
      opened += event.kind == UsbLink::Event::Kind::Opened;
    }
    if (i % 3 == 0) link.send(UsbToComputer::Publish, bytes);
    now += mutator.below(50);
    (void)link.next_frame(now);
    link.tick(now);
    if (i % 200 != 0) continue;
    link.receive(Bytes{0}, now);
    link.receive(check::Computer::open(static_cast<uint32_t>(i + 100000)), now);
    CHECK(link.is_open());
  }
  CHECK(opened > rounds(20000) / 1000);
}

TEST(fuzz_links) {
  Device device = hall_device();
  Bridge bridge = ready_bridge(device);
  const Mac& mac = device.mac;
  const uint64_t mark = key_mark(device.key);
  Mutator mutator({check::text(links_text({
      {mac, mark, "button", "single", mac, "relay", kToggle},
      {mac, mark, "button", "long press", mac, "relay", "ON+300"},
      {mac, mark, "temperature", "above 60.5 57", mac, "relay", "OFF+0"},
      {mac, mark, "button", "single", mac, "relay", "ON", mac_text(mac) + " temperature below 40"},
      {mac, mark, "button", "double", mac, "relay", "ON", "time 22:00 06:00"},
  }))});
  size_t used = 0;
  for (size_t i = rounds(20000); i > 0; --i) {
    const Bytes bytes = mutator.next();
    const std::string_view changed(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (Result<std::vector<ControlLink>> links = parse_links(changed); links) {
      used += !links->empty();
      // The bridge's copy and the one on the broker have to stay the same.
      CHECK(parse_links(links_text(*links)).value() == *links);
      for (const ControlLink& link : *links) {
        const LinkAction action = parse_action(link.command);
        CHECK(action.command.size() <= link.command.size());
        const Entity sensor = make_entity(1, EntityKind::Sensor, "temperature", "Temperature");
        // It can't have begun and be over with the same value
        if (is_met(sensor, link.when, 1e30f) == true) {
          CHECK(is_met(sensor, link.when, -1e30f) != true);
        }
        CHECK(link.only_if.empty() || parse_only_if(link.only_if).has_value());
      }
      mutator.keep(bytes);
    }
    bridge.on_mqtt_message("espnow2mqtt/bridge/links", changed, kNow);
    if (i % 10 == 0) receive(bridge, device.report(Report{{{1, static_cast<float>(i % 90)}}}));
    if (i % 10 == 5) receive(bridge, device.report(Report{{{2, EnumIndex{0}}}}));
  }
  CHECK(used > rounds(20000) / 50);
}

// A device whose firmware sends garbage under a valid seal.
TEST(fuzz_bridge_with_sealed_payloads) {
  Device device = hall_device();
  device.set(every_kind());
  Bridge bridge = ready_bridge(device);
  std::vector<Bytes> corpus = device_payloads();
  const std::vector<Bytes> parts = *split_description(device.description);
  corpus.insert(corpus.end(), parts.begin(), parts.end());
  Mutator mutator(std::move(corpus));
  const PacketType types[] = {PacketType::Report, PacketType::Hello, PacketType::Call,
                              PacketType::Describe, PacketType::Picture};
  size_t used = 0;
  uint64_t now = kNow;
  for (size_t i = rounds(5000); i > 0; --i) {
    Bytes payload = mutator.next();
    if (payload.size() > kMaxSealedPayload) payload.resize(kMaxSealedPayload);
    now += 10;
    Effects effects =
        receive(bridge, device.frame(types[mutator.below(std::size(types))], ByteView(payload)), now);
    used += !effects.refused;
    for (const Publish& p : effects.publish) {
      if (p.payload.empty() || p.topic == bridge.id().topic(kPermitJoinPart)) continue;
      if (p.topic.find("/picture/") != std::string::npos) continue;
      if (!looks_like_json(p.payload)) {
        check::fail(__FILE__, __LINE__, p.topic + " got " + p.payload);
        return;
      }
    }
  }
  CHECK(used > rounds(5000) / 50);
}

// A bridge that answers with garbage under a valid seal.
TEST(fuzz_device_with_sealed_payloads) {
  DeviceConfig config;
  config.mac = hall_device().mac;
  config.description = every_kind();
  config.listening = true;
  DeviceFlash flash;
  flash.key = {{7}};
  flash.bridge = kBridge;
  flash.paired = 1;
  DeviceSession session = *DeviceSession::boot(config, flash);
  uint64_t now = 1;
  flash = *session.tick(now).save;
  const DeviceFlash paired = flash;
  const std::vector<Bytes> corpus = bridge_payloads();
  const PacketType types[] = {PacketType::Ack, PacketType::State, PacketType::Set};
  Mutator mutators[] = {Mutator({corpus[0]}), Mutator({corpus[1]}), Mutator({corpus[2]})};
  uint32_t counter = 0;
  size_t effects_seen = 0;
  for (size_t i = rounds(5000); i > 0; --i) {
    now += 200;
    (void)session.watch({"light.desk", "sensor.a#unit"});
    DeviceEffects effects = session.tick(now);
    if (!effects.send) continue;
    const uint32_t waiting = peek_header(effects.send->bytes)->seq.counter;
    const size_t type = i % 3;
    Bytes payload = mutators[type].next();
    if (payload.size() > kMaxSealedPayload) payload.resize(kMaxSealedPayload);
    // The right counter, so that the rest of the payload matters.
    const Bytes prefix = encode(Ack{waiting});
    for (size_t at = 0; at < 4 && at < payload.size(); ++at) payload[at] = prefix[at];
    const Header header{types[type], kBridge, Seq{3, counter++}, flash.epoch, 0, 2};
    effects = session.receive(*seal(flash.key, header, payload), kBridge, now + 1);
    for (const ReportItem& command : effects.commands) {
      CHECK(check_item(config.description, command).ok());
    }
    effects_seen += !effects.commands.empty() || !effects.states.empty();
    if (session.paired()) continue;
    CHECK(effects.notice == Notice::Forgotten);
    session = *DeviceSession::boot(config, paired);
    flash = *session.tick(now).save;
  }
  CHECK(effects_seen > rounds(5000) / 50);
}
