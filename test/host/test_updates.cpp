// Firmware updates through the bridge: a DeviceDriver on a simulated chip with
// two app partitions, a real Bridge and a broker that keeps retained messages.

#include <algorithm>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "bridge_rig.h"
#include "check.h"
#include "espnow2mqtt/base64.h"
#include "espnow2mqtt/bridge.h"
#include "espnow2mqtt/device_driver.h"
#include "signer.h"
#include "topics.h"

using namespace e2m;

namespace {

const Mac kDeviceMac = {0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc3};
const Mac kBridgeMac = {0x34, 0x85, 0x18, 0x0d, 0x0e, 0x0f};
const Mac kRelayMac = {0x60, 0x55, 0xf9, 0x01, 0x02, 0x03};
const Mac kSlowRelayMac = {0x60, 0x55, 0xf9, 0x01, 0x02, 0x04};
constexpr uint8_t kHome = 11;
const std::string kStatus = "espnow2mqtt/246f28a1b2c3/update";
const std::string kInstall = "espnow2mqtt/246f28a1b2c3/set/e2m_update";

const Signer& owner() {
  static const Signer signer;
  return signer;
}

// A build is its content here, so that a simulated chip can run it.
struct Firmware {
  std::string product = "remote";
  std::string version = "1.0.0";
  uint32_t build = 1;
  uint32_t size = 9001;
  bool works = true;  // false: it starts but can't use the radio

  Bytes image() const {
    Bytes bytes(size);
    std::mt19937 random(build);
    for (uint8_t& byte : bytes) byte = static_cast<uint8_t>(random());
    return bytes;
  }

  Manifest manifest(const Signer& signer = owner()) const {
    Manifest m;
    m.product = product;
    m.version = version;
    m.build = build;
    m.size = size;
    Sha256 hash;
    hash.add(image());
    m.sha256 = *hash.finish();
    const Bytes unsigned_ = *encode(m);
    m.signature = signer.sign(ByteView(unsigned_).first(unsigned_.size() - m.signature.size()));
    return m;
  }
};

std::string text(const Bytes& bytes) { return std::string(bytes.begin(), bytes.end()); }

struct World;

struct Chip final : DevicePort {
  explicit Chip(World& w) : world(w) {}

  World& world;
  DeviceFlash flash;
  DeviceRtc memory;
  WakeReason reason = WakeReason::Reset;
  bool radio = false;
  uint8_t channel = 0;
  std::optional<Sleep> asleep;
  bool restarting = false;
  std::vector<std::string> logs;

  uint32_t erase_ms = 0;  // for each 4 KB of a new firmware
  bool hears_while_storing_ = true;
  bool takes_long_frames_ = false;
  int asked_ahead = 0;     // for more, before it stored a part
  size_t heard = SIZE_MAX;  // frames that a chip with one processor has had time to take

  // The partitions.
  bool updatable = true;
  bool way_back = true;    // false: like an ESP8266, with room for only one firmware that runs
  Bytes other;             // the app partition that doesn't run
  bool other_first = false;  // what the bootloader starts next
  bool on_trial = false;
  std::optional<UpdateProblem> broken;

  Mac mac() override { return kDeviceMac; }
  uint64_t now_ms() override;
  WakeReason wake_reason() override { return reason; }
  DeviceRtc take_rtc() override { return std::exchange(memory, DeviceRtc{}); }
  void keep_rtc(const DeviceRtc& rtc) override { memory = rtc; }
  void log(const char* line) override { logs.push_back(line); }
  std::optional<DeviceFlash> load() override { return flash; }
  bool save(const DeviceFlash& next) override {
    flash = next;
    return true;
  }
  bool start_radio(bool hears_devices) override;
  void stop_radio() override { radio = false; }
  void set_channel(uint8_t next) override { channel = next; }
  void send(const Frame& frame) override;
  std::optional<HeardFrame> receive() override;
  void deep_sleep(const Sleep& sleep) override { asleep = sleep; }
  void restart() override { restarting = true; }
  void pass(uint32_t ms);

  bool can_update() override { return updatable; }
  bool keeps_old_firmware() override { return way_back; }
  std::optional<UpdateProblem> store_firmware(const FirmwarePart& part) override;
  std::optional<UpdateProblem> keep_part(const FirmwarePart& part) {
    if (broken) return broken;
    if (part.offset == 0) other.clear();
    CHECK_EQ(part.offset, other.size());
    other.insert(other.end(), part.data.begin(), part.data.end());
    CHECK_EQ(part.last, other.size() == part.size);
    if (part.offset == 0 || part.offset / 4096 != other.size() / 4096) pass(erase_ms);
    if (part.last) other_first = true;
    return std::nullopt;
  }
  bool hears_while_storing() override { return hears_while_storing_; }
  bool takes_long_frames() override { return takes_long_frames_; }
  bool firmware_on_trial() override { return on_trial; }
  void keep_firmware() override { on_trial = false; }
};

struct World {
  uint64_t now = 100000;
  std::mt19937 random{7};
  std::optional<Bridge> bridge;
  uint32_t bridge_epoch = 0;
  std::map<std::string, std::string> retained;
  std::set<std::string> subscribed;
  std::deque<std::pair<std::string, std::string>> to_bridge;
  std::deque<HeardFrame> to_device;
  struct Copy {
    uint64_t at;
    Mac relay;
    Bytes frame;
  };
  std::deque<Copy> copies;  // that a relay passes on
  bool has_relay = false;
  bool relay_is_old = false;  // passes on no long frames
  int strangers = 0;       // radios that send copies of each frame from other addresses
  double direct_loss = 0;  // between the bridge and the device, but not through the relay
  int relayed_answers = 0;
  bool has_slow_relay = false;  // passes on no long frames, but is the first one each time
  int slow_answers = 0;
  double loss = 0;
  bool in_range = true;
  int frames = 0;
  std::string download;        // what the bridge said about the last one
  std::string diagnostics;     // and about the contact with the device
  std::vector<Fetch> fetches;  // that the device sent
  std::function<void(std::vector<Frame>&)> change_answer = [](std::vector<Frame>&) {};

  std::map<uint32_t, Firmware> released;
  Firmware running;
  std::optional<Firmware> previous;
  SigningKey trusted = owner().public_key();
  bool stays_awake = false;
  bool accepts_risk = false;
  Chip chip{*this};
  Updates updates{};
  std::unique_ptr<DeviceDriver> driver;
  uint8_t sensor = 0;

  World() {
    start_bridge();
    mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
    start();
    driver->set(sensor, 1);
    settle();
    REQUIRE(chip.flash.paired);
  }

  void start_bridge() {
    subscribed.clear();
    to_bridge.clear();
    bridge.emplace(kBridgeMac, ++bridge_epoch, now);
    keep(bridge->on_mqtt_connected(now));
    keep(bridge->on_mqtt_message(bridge->id().topic(kClaimPart), claim_text({kBridgeMac}), now));
    now += kRequestLifetimeMs;
  }

  void keep(Effects effects) {
    for (const std::string& topic : effects.unsubscribe) subscribed.erase(topic);
    clear_retained(retained, subscribed, effects.clear);
    for (const std::string& topic : effects.subscribe) {
      subscribed.insert(topic);
      each_retained(retained, topic, [&](const auto& found, const auto& payload) {
        to_bridge.emplace_back(found, payload);
      });
    }
    for (Publish& p : effects.publish) {
      if (p.topic == "espnow2mqtt/" + mac_text(kDeviceMac) + "/download") download = p.payload;
      if (p.topic == "espnow2mqtt/" + mac_text(kDeviceMac) + "/diagnostics") diagnostics = p.payload;
      if (p.retain) p.payload.empty() ? void(retained.erase(p.topic)) : void(retained[p.topic] = p.payload);
    }
    change_answer(effects.send);
    for (Frame& frame : effects.send) {
      const bool relayed = frame.to == kRelayMac || frame.to == kSlowRelayMac;
      relayed_answers += relayed;
      slow_answers += frame.to == kSlowRelayMac;
      if (!relayed && frame.to != kDeviceMac) continue;  // to a stranger
      const bool only_short = frame.to == kSlowRelayMac || (relayed && relay_is_old);
      if (only_short && frame.bytes.size() > kMaxFrame) continue;
      if (lost(loss) || (frame.to == kRelayMac ? !has_relay : !relayed && lost(direct_loss))) continue;
      to_device.push_back({relayed ? frame.to : kBridgeMac, std::move(frame.bytes)});
    }
  }

  void mqtt(const std::string& topic, const std::string& payload) {
    keep(bridge->on_mqtt_message(topic, payload, now));
  }

  // It is a device of the bridge too, and says there what it can do.
  void add_relay(bool passes_long_frames) {
    has_relay = true;
    rig::Device relay{kRelayMac, {{9, 8, 7}}, 1, 0, bridge_epoch};
    relay.set(rig::hall_node());
    bridge->restore({kRelayMac, {relay.key, {}}});
    mqtt(owner_topic(kRelayMac), owner_text({kBridgeMac, 1, key_mark(relay.key)}));
    std::vector<Bytes> frames = relay.describe();
    Hello hello;
    hello.listening = true;
    hello.passes_long_frames = passes_long_frames;
    frames.push_back(relay.hello(hello));
    for (const Bytes& frame : frames) keep(bridge->receive(frame, RadioInfo{kRelayMac, -40}, now));
    to_device.clear();
  }

  void disconnect() {
    bridge->on_mqtt_disconnected();
    subscribed.clear();
    to_bridge.clear();
  }

  void connect() {
    keep(bridge->on_mqtt_connected(now));
    mqtt(bridge->id().topic(kClaimPart), claim_text({kBridgeMac}));
  }

  void publish(const std::string& topic, const std::string& payload) {
    payload.empty() ? void(retained.erase(topic)) : void(retained[topic] = payload);
    if (listens_to(subscribed, topic)) to_bridge.emplace_back(topic, payload);
  }

  void release(const Firmware& firmware, const Signer& signer = owner()) {
    released[firmware.build] = firmware;
    const Bytes image = firmware.image();
    for (uint32_t i = 0; i * kFirmwareBlock < image.size(); ++i) {
      const ByteView block = ByteView(image).skip(i * kFirmwareBlock).first(kFirmwareBlock);
      publish(block_topic(firmware.product, firmware.build, i),
              std::string(block.begin(), block.end()));
    }
    publish(manifest_topic(firmware.product), text(*encode(firmware.manifest(signer))));
  }

  bool lost(double part) { return std::uniform_real_distribution<>(0, 1)(random) < part; }

  void start(WakeReason why = WakeReason::Reset) {
    if (why == WakeReason::Reset) chip.memory = DeviceRtc{};
    // What the bootloader does.
    if (chip.on_trial) {
      running = *previous;  // it was not kept, so back to the old one
      chip.on_trial = false;
    } else if (chip.other_first) {
      previous = running;
      const auto found = std::find_if(released.begin(), released.end(), [&](const auto& r) {
        return r.second.image() == chip.other;
      });
      REQUIRE(found != released.end());
      running = found->second;
      chip.on_trial = chip.way_back;
    }
    chip.other_first = false;
    chip.reason = why;
    chip.radio = false;
    chip.asleep.reset();
    chip.restarting = false;
    to_device.clear();

    updates = Updates{};
    std::strncpy(updates.product, running.product.c_str(), sizeof updates.product - 1);
    std::strncpy(updates.version, running.version.c_str(), sizeof updates.version - 1);
    std::strncpy(updates.public_key, to_base64(trusted).c_str(), sizeof updates.public_key - 1);
    updates.build = running.build;
    DeviceOptions options;
    options.name = "Remote";
    if (!chip.way_back) options.model = "ESP8266";
    options.stays_awake = stays_awake;
    options.updates = &updates;
    options.accept_update_risk = accepts_risk;
    driver = std::make_unique<DeviceDriver>(chip, options);
    Entity e;
    e.kind = EntityKind::Sensor;
    e.key = "sensor";
    sensor = driver->add(e);
    driver->begin();
  }

  void deliver() {
    const auto [topic, payload] = to_bridge.front();
    to_bridge.pop_front();
    if (listens_to(subscribed, topic)) keep(bridge->on_mqtt_message(topic, payload, now));
  }

  void step() {
    if (!to_bridge.empty() && now % 7 == 0) deliver();  // the broker takes a moment
    keep(bridge->tick(now));
    if (!copies.empty() && copies.front().at <= now) {
      const Copy copy = std::move(copies.front());
      copies.pop_front();
      keep(bridge->receive(copy.frame, RadioInfo{copy.relay, -40}, now));
    }
    chip.heard = chip.hears_while_storing_ ? SIZE_MAX : to_device.size();
    driver->loop();
    ++now;
  }

  // Runs until the device sleeps. Restarts happen as on a real chip.
  void settle(uint32_t limit_ms = 20 * 60 * 1000) {
    const uint64_t end = now + limit_ms;
    while (now < end) {
      if (chip.restarting) start();
      if (chip.asleep) return;
      if (!stays_awake) driver->sleep({60000, {}});
      step();
    }
  }

  // A battery device that wakes to report.
  void wake() {
    while (!to_bridge.empty()) deliver();
    now += 60000;
    start(WakeReason::Timer);
    driver->set(sensor, static_cast<int>(now));
    settle();
  }

  bool status_has(const std::string& part) {
    return retained[kStatus].find(part) != std::string::npos;
  }
};

uint64_t Chip::now_ms() { return world.now; }
void Chip::pass(uint32_t ms) { world.now += ms; }
std::optional<UpdateProblem> Chip::store_firmware(const FirmwarePart& part) {
  asked_ahead += world.fetches.back().value > part.offset;
  return keep_part(part);
}
bool Chip::start_radio(bool) { return radio = true; }
void Chip::send(const Frame& frame) {
  CHECK(radio);
  ++world.frames;
  const Result<Packet> packet = open(flash.key, frame.bytes);
  if (packet && packet->header.type == PacketType::Fetch) {
    world.fetches.push_back(*decode_fetch(packet->payload));
  }
  if (!world.running.works || !world.in_range || channel != kHome || world.lost(world.loss)) return;
  if (frame.to == kBroadcast) {
    Bytes copy = frame.bytes;
    set_ttl(copy, kTtl - 1);
    if (world.has_slow_relay) world.copies.push_back({world.now + 4, kSlowRelayMac, copy});
    if (world.has_relay) world.copies.push_back({world.now + 5, kRelayMac, copy});
  }
  for (int i = 0; i < world.strangers; ++i) {
    const Mac other{0x66, 1, 2, 3, 4, static_cast<uint8_t>(world.random())};
    world.keep(world.bridge->receive(frame.bytes, RadioInfo{other, -30}, world.now));
  }
  if (world.lost(world.direct_loss)) return;
  world.keep(world.bridge->receive(frame.bytes, RadioInfo{kDeviceMac, -40}, world.now));
}
std::optional<HeardFrame> Chip::receive() {
  if (world.to_device.empty() || heard == 0) return std::nullopt;
  --heard;
  HeardFrame frame = std::move(world.to_device.front());
  world.to_device.pop_front();
  return frame;
}

Firmware build(uint32_t number, const char* version = "1.1.0") {
  Firmware f;
  f.build = number;
  f.version = version;
  return f;
}

}  // namespace

TEST(a_manifest_comes_back_as_it_was_signed) {
  const Firmware firmware = build(7);
  const Manifest m = firmware.manifest();
  const Bytes encoded = *encode(m);
  CHECK(encoded.size() <= kFirmwareChunk);
  const Result<Manifest> back = decode_manifest(encoded);
  REQUIRE_OK(back);
  CHECK_EQ(back->product, std::string("remote"));
  CHECK_EQ(back->build, 7u);
  CHECK(is_authentic(*back, owner().public_key()));

  // No bit of it can change.
  for (size_t bit = 0; bit < encoded.size() * 8; ++bit) {
    Bytes changed = encoded;
    changed[bit / 8] ^= static_cast<uint8_t>(1 << bit % 8);
    const Result<Manifest> read = decode_manifest(changed);
    CHECK(!read || !is_authentic(*read, owner().public_key()));
  }
  CHECK(!is_authentic(m, Signer().public_key()));

  Manifest longest = m;
  longest.product = std::string(kMaxProduct, 'x');
  longest.version = std::string(kMaxFirmwareVersion, 'x');
  const Result<Bytes> most = encode(longest);
  REQUIRE_OK(most);
  CHECK(most->size() <= kFirmwareChunk);
}

// Made by tools/ota.py with the test's key and image in test/tools.
TEST(a_manifest_from_the_tool_is_authentic) {
  const Result<Manifest> m = decode_manifest(check::hex(
      "65326d2d6669726d776172652d310667617264656e05312e322e3005000000e1100000"
      "24a5ce89b1c38cb46413a6e35bda610ae19b6c09bd987dea00d717f49cc8406d"
      "aaf5101c088ffdcb766b5525d9f4fbcbc61223297aa66f85107b6b10a280fa6b"
      "961d9dbc02f954cd97d0f7983135e51f2e3cb3bb1b788bc8126430257fd5f697"));
  REQUIRE_OK(m);
  CHECK_EQ(m->product, std::string("garden"));
  CHECK_EQ(m->version, std::string("1.2.0"));
  CHECK_EQ(m->build, 5u);
  CHECK_EQ(m->size, 4321u);
  const Result<Bytes> point = from_base64(
      "BCbvzr0O6eNKZpGH4Ys6kSKy9zOUW2Scyfn5Ien52tgSkCOL3pzHuzMNFQxncE3SWucFUgV0S28xv0BwdFhy0OY=");
  REQUIRE_OK(point);
  SigningKey key;
  REQUIRE(point->size() == key.size());
  std::copy(point->begin(), point->end(), key.begin());
  CHECK(is_authentic(*m, key));
}

TEST(firmware_topics_come_back) {
  const std::string block = block_topic("remote", 12, 345);
  CHECK_EQ(block, std::string("espnow2mqtt/firmware/remote/12/345"));
  const auto parsed = parse_firmware_topic(block);
  REQUIRE(parsed.has_value());
  CHECK(parsed->product == "remote" && parsed->build == 12u && parsed->index == 345u);
  const std::string manifest = manifest_topic("remote");
  CHECK(!parse_firmware_topic(manifest)->build.has_value());
  for (const char* wrong :
       {"espnow2mqtt/firmware/", "espnow2mqtt/firmware/A", "espnow2mqtt/firmware/a/1",
        "espnow2mqtt/firmware/a/1/", "espnow2mqtt/firmware/a/1/2/3", "espnow2mqtt/firmware/a/x/1",
        "espnow2mqtt/firmware/a/-1/1", "espnow2mqtt/firmware/a/4294967296/1", "other/a/1/2"}) {
    CHECK(!parse_firmware_topic(wrong).has_value());
  }
}

TEST(a_sleeping_device_installs_only_when_the_user_asks) {
  World world;
  CHECK(world.status_has("\"latest_version\":\"1.0.0 (build 1)\""));
  world.release(build(2));
  world.wake();
  CHECK(world.status_has("\"title\":\"remote\""));
  CHECK(world.status_has("\"installed_version\":\"1.0.0 (build 1)\""));
  CHECK(world.status_has("\"latest_version\":\"1.1.0 (build 2)\""));
  CHECK_EQ(world.running.build, 1u);

  world.mqtt(kInstall, "INSTALL");
  CHECK(world.status_has("\"in_progress\":true"));
  world.wake();
  CHECK_EQ(world.running.build, 2u);
  CHECK(!world.chip.on_trial);
  CHECK(world.status_has("\"installed_version\":\"1.1.0 (build 2)\""));
  CHECK(world.status_has("\"in_progress\":false"));
  CHECK(world.status_has("\"release_summary\":\"\""));
  CHECK_EQ(world.subscribed.count(block_topic("remote", 2, 0)), 0u);

  // Later wakes are as short as before.
  world.wake();
  const int before = world.frames;
  world.wake();
  CHECK(world.frames - before < 5);
  CHECK_EQ(world.running.build, 2u);
}

TEST(a_device_on_mains_power_installs_at_once_and_reports_meanwhile) {
  World world;
  world.stays_awake = true;
  world.start();
  world.settle(5000);
  Firmware big = build(2);
  big.size = 240000;
  world.release(big);
  world.settle(1000);
  world.mqtt(kInstall, "INSTALL");
  world.settle(400);
  CHECK(world.status_has("\"in_progress\":true"));
  CHECK(!world.status_has("\"update_percentage\":null"));
  world.driver->set(world.sensor, 77);
  world.settle(200);
  CHECK_EQ(world.running.build, 1u);
  CHECK_EQ(world.retained["espnow2mqtt/246f28a1b2c3/state/sensor"], std::string("77"));
  world.settle(120000);
  CHECK_EQ(world.running.build, 2u);
  CHECK(!world.chip.on_trial);
}

TEST(an_update_gets_through_a_bad_radio) {
  for (const uint32_t seed : {1u, 2u, 3u, 4u, 5u, 6u}) {
    World world;
    world.random.seed(seed);
    Firmware big = build(2);
    big.size = 100000 + seed;
    world.release(big);
    world.wake();
    world.mqtt(kInstall, "INSTALL");
    world.loss = 0.15;
    for (int i = 0; i < 4 && world.running.build == 1; ++i) world.wake();
    CHECK_EQ(world.running.build, 2u);
    CHECK(world.chip.other == big.image());
  }
}

// They would hide for hours how the device reaches the bridge otherwise.
TEST(the_packets_of_an_update_are_not_in_the_packet_loss) {
  World world;
  for (int i = 0; i < 20; ++i) world.wake();
  CHECK(world.diagnostics.find("\"loss\":0,") != std::string::npos);
  Firmware big = build(2);
  big.size = 100000;
  world.release(big);
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  world.change_answer = [&world](std::vector<Frame>&) {
    world.loss = world.fetches.empty() || world.running.build == 2 ? 0 : 0.4;
  };
  for (int i = 0; i < 4 && world.running.build == 1; ++i) world.wake();
  REQUIRE(world.running.build == 2);
  world.loss = 0;
  world.wake();
  world.wake();
  CHECK_EQ(world.diagnostics.substr(0, world.diagnostics.find(",\"route")), std::string("{\"rssi\":-40,\"loss\":0"));
}

TEST(a_device_fetches_five_chunks_at_a_time) {
  World world;
  Firmware big = build(2);
  big.size = 100100;
  world.release(big);
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  world.wake();
  CHECK_EQ(world.running.build, 2u);
  CHECK(world.chip.other == big.image());
  std::set<uint32_t> offsets;
  for (const Fetch& fetch : world.fetches) {
    if (fetch.step != FetchStep::Data) continue;
    CHECK_EQ(int{fetch.chunks}, 5);
    offsets.insert(fetch.value);
  }
  CHECK_EQ(offsets.size(), 101u);
}

// While a chip erases a part of its flash, it can't ask again, and some take no frames either
TEST(a_slow_flash_does_not_count_as_lost_frames) {
  for (const bool hears : {true, false}) {
    World world;
    world.chip.erase_ms = 120;
    world.chip.hears_while_storing_ = hears;
    Firmware big = build(2);
    big.size = 100100;
    world.release(big);
    world.wake();
    world.mqtt(kInstall, "INSTALL");
    world.fetches.clear();
    int answers = 0;
    world.change_answer = [&](std::vector<Frame>& frames) { answers += frames.size() > 1; };
    world.wake();
    CHECK_EQ(world.running.build, 2u);
    CHECK(world.chip.other == big.image());
    // An ESP8266 would miss the answer while it writes
    CHECK(hears ? world.chip.asked_ahead >= 90 : world.chip.asked_ahead == 0);
    std::set<uint32_t> offsets;
    for (const Fetch& fetch : world.fetches) {
      if (fetch.step == FetchStep::Data) {
        CHECK_EQ(int{fetch.chunks}, 5);
        offsets.insert(fetch.value);
      }
      if (fetch.step != FetchStep::Done) continue;
      const DownloadReport report = unpack_report(fetch.value);
      CHECK_EQ(report.lost, 0u);
      CHECK_EQ(report.storing_ms, 25u * 120);
    }
    CHECK_EQ(offsets.size(), 101u);
    CHECK_EQ(answers, 100);  // each of them came once
    CHECK(world.download.find("\"storing_ms\":3000,") != std::string::npos);
  }
}

// Updates a device, and returns the last Fetch for each part of the firmware.
std::map<uint32_t, Fetch> update_with(uint8_t ways, bool takes_long_frames,
                               std::function<void(std::vector<Frame>&)> change_answer) {
  World world;
  world.chip.takes_long_frames_ = takes_long_frames;
  world.bridge->can_send(ways);
  Firmware big = build(2);
  big.size = 101300;
  world.release(big);
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  world.change_answer = std::move(change_answer);
  world.fetches.clear();
  const uint64_t start = world.now;
  world.wake();
  CHECK_EQ(world.running.build, 2u);
  CHECK(world.chip.other == big.image());
  CHECK(world.now - start < 120000);
  std::map<uint32_t, Fetch> data;
  for (const Fetch& fetch : world.fetches) {
    if (fetch.step == FetchStep::Data) data[fetch.value] = fetch;
  }
  return data;
}

TEST(only_chips_that_can_use_long_and_fast_frames) {
  for (const uint8_t ways : {0, int{kLongChunks}, int{kFastRate}, int{kAllWays}}) {
    for (const bool takes_long_frames : {false, true}) {
      size_t longest = 0;
      size_t fast = 0;
      const std::map<uint32_t, Fetch> fetches =
          update_with(ways, takes_long_frames, [&](std::vector<Frame>& frames) {
            for (const Frame& frame : frames) {
              longest = std::max(longest, frame.bytes.size());
              fast += frame.rate != Rate::Mbit1;
            }
          });
      const bool is_long = takes_long_frames && ways & kLongChunks;
      CHECK_EQ(fetches.size(), is_long ? 51u : 102u);
      CHECK_EQ(longest > kMaxFrame, is_long);
      CHECK(longest <= kMaxLongFrame);
      if (ways & kFastRate) {
        CHECK_EQ(fast, is_long ? 102u : 507u);
      } else {
        CHECK_EQ(fast, 0u);
      }
      for (const auto& [value, fetch] : fetches) {
        CHECK_EQ(int{fetch.ways}, is_long ? ways : ways & kFastRate);
        CHECK_EQ(int{fetch.chunks}, is_long ? 2 : 5);
      }
    }
  }
}

TEST(a_device_goes_back_to_short_and_slow_frames_if_the_others_do_not_arrive) {
  using Frames = std::vector<Frame>;
  const auto without = [](auto is_lost) {
    return update_with(kAllWays, true, [=](Frames& frames) {
      frames.erase(std::remove_if(frames.begin(), frames.end(), is_lost), frames.end());
    });
  };
  const auto count = [](const std::map<uint32_t, Fetch>& fetches, int ways) {
    return std::count_if(fetches.begin(), fetches.end(),
                         [&](const auto& fetch) { return fetch.second.ways == ways; });
  };

  // The device is too far away for the higher rate
  std::map<uint32_t, Fetch> fetches = without([](const Frame& frame) { return frame.rate != Rate::Mbit1; });
  CHECK(count(fetches, kAllWays) <= 6);
  CHECK(count(fetches, kLongChunks) >= 50);
  CHECK_EQ(count(fetches, 0), 0);

  fetches = without([](const Frame& frame) { return frame.bytes.size() > kMaxFrame; });
  CHECK(count(fetches, kAllWays) <= 6);
  CHECK(count(fetches, kLongChunks) >= 50);  // the bridge sends short ones at the lowest rate

  // A bad moment in the middle, in which hardly anything arrives. After it, most of the rest comes
  // the fast way again.
  int answers = 0;
  fetches = update_with(kAllWays, true, [&](Frames& frames) {
    if (frames.empty() || frames[0].bytes.size() < 100) return;
    if (++answers > 10 && answers < 30) frames.clear();
  });
  CHECK(count(fetches, kAllWays) < static_cast<long>(fetches.size()));
  CHECK_EQ(int{fetches.rbegin()->second.ways} & kFastRate, int{kFastRate});
  CHECK(count(fetches, kAllWays) >= 25);

  // One lost frame now and then changes nothing
  int frames = 0;
  fetches = without([&](const Frame&) { return ++frames % 20 == 0; });
  CHECK_EQ(count(fetches, kAllWays), static_cast<long>(fetches.size()));
}

TEST(the_bridge_says_how_it_sent_a_firmware) {
  World world;
  world.chip.takes_long_frames_ = true;
  world.chip.erase_ms = 100;  // or there is nothing to report
  world.bridge->can_send(kAllWays);
  Firmware big = build(2);
  big.size = 101300;
  world.release(big);
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  world.change_answer = [&](std::vector<Frame>& frames) {
    for (const Frame& frame : frames) {
      if (frame.bytes.size() > kMaxFrame) world.bridge->sent(frame, 1500, true);
    }
  };
  world.bridge->sent(Frame{kDeviceMac, {}}, 7000, false);  // before the download
  world.wake();
  CHECK_EQ(world.running.build, 2u);
  const auto says = [&](const char* part) { return world.download.find(part) != std::string::npos; };
  CHECK(says("\"size\":101300,\"long_fast\":51,\"long\":0,\"fast\":0,\"normal\":0,"));
  CHECK(says("\"mbit_11\":102,\"mbit_5\":0,\"mbit_1\":0,\"unconfirmed\":0,\"packet_us\":1500}"));
}

// The bridge doesn't get to know the signal at the device, only if its radio confirms a frame
TEST(the_bridge_sends_a_firmware_at_the_highest_rate_that_gets_through) {
  const auto update_at = [](std::function<Rate(int)> highest) {
    World world;
    world.chip.takes_long_frames_ = true;
    world.bridge->can_send(kAllWays);
    Firmware big = build(2);
    big.size = 600000;
    world.release(big);
    world.wake();
    world.mqtt(kInstall, "INSTALL");
    std::map<Rate, int> sent;
    int count = 0;
    world.change_answer = [&](std::vector<Frame>& frames) {
      std::vector<Frame> arrive;
      for (Frame& frame : frames) {
        if (frame.bytes.size() < kFirmwareChunk) {  // no data
          arrive.push_back(std::move(frame));
          continue;
        }
        const bool gets_through = frame.rate <= highest(count++);
        ++sent[frame.rate];
        world.bridge->sent(frame, 1500, gets_through);
        if (gets_through) arrive.push_back(std::move(frame));
      }
      frames = std::move(arrive);
    };
    world.wake();
    CHECK_EQ(world.running.build, 2u);
    return sent;
  };

  std::map<Rate, int> sent = update_at([](int) { return Rate::Mbit11; });
  CHECK_EQ(sent[Rate::Mbit5] + sent[Rate::Mbit1], 0);

  sent = update_at([](int) { return Rate::Mbit5; });
  CHECK(sent[Rate::Mbit5] >= 550);
  CHECK(sent[Rate::Mbit11] <= 12);
  CHECK_EQ(sent[Rate::Mbit1], 0);

  sent = update_at([](int) { return Rate::Mbit1; });
  CHECK(sent[Rate::Mbit1] >= 550);

  // Only a bad moment
  sent = update_at([](int i) { return i > 100 && i < 110 ? Rate::Mbit1 : Rate::Mbit11; });
  CHECK(sent[Rate::Mbit11] >= 500);

  // One frame now and then says nothing about the rate
  sent = update_at([](int i) { return i % 20 == 0 ? Rate::Mbit1 : Rate::Mbit11; });
  CHECK_EQ(sent[Rate::Mbit5] + sent[Rate::Mbit1], 0);
}

// At the lowest rate, a long frame is in the air for 12 ms, and most get lost if some do
TEST(the_bridge_sends_no_long_frames_at_the_lowest_rate) {
  World world;
  world.chip.takes_long_frames_ = true;
  world.bridge->can_send(kAllWays);
  Firmware big = build(2);
  big.size = 101300;
  world.release(big);
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  int slow_and_long = 0;
  world.change_answer = [&](std::vector<Frame>& frames) {
    std::vector<Frame> arrive;
    for (Frame& frame : frames) {
      const bool gets_through = frame.rate == Rate::Mbit1;
      if (gets_through && frame.bytes.size() > kMaxFrame) ++slow_and_long;
      world.bridge->sent(frame, 1500, gets_through);
      if (gets_through) arrive.push_back(std::move(frame));
    }
    frames = std::move(arrive);
  };
  world.wake();
  CHECK_EQ(world.running.build, 2u);
  CHECK(slow_and_long <= 1);  // the end, if less than two chunks are left
}

// The bridge has heard the device itself before the update, but not since then
TEST(an_update_does_not_go_back_to_a_way_that_is_gone) {
  World world;
  world.add_relay(true);
  Firmware big = build(2);
  big.size = 101300;
  world.release(big);
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  world.direct_loss = 1;
  int direct = 0;
  int relayed = 0;
  world.change_answer = [&](std::vector<Frame>& frames) {
    for (const Frame& frame : frames) {
      if (frame.bytes.size() >= kFirmwareChunk) ++(frame.to == kRelayMac ? relayed : direct);
    }
    // The relay has trouble too
    const bool has_data = !frames.empty() && frames[0].bytes.size() >= kFirmwareChunk;
    if (has_data && world.random() % 3 == 0) frames.clear();
  };
  world.wake();
  CHECK_EQ(world.running.build, 2u);
  CHECK(relayed >= 500);
  CHECK_EQ(direct, 0);
}

// The device hears the bridge itself, and so it would never need the relay
TEST(an_update_leaves_a_way_that_only_works_at_the_lowest_rate) {
  World world;
  world.chip.takes_long_frames_ = true;
  world.bridge->can_send(kAllWays);
  world.add_relay(true);
  Firmware big = build(2);
  big.size = 401300;
  world.release(big);
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  world.direct_loss = 0.1;  // so that some packets come only through the relay
  std::map<Mac, int> sent;
  world.change_answer = [&](std::vector<Frame>& frames) {
    std::vector<Frame> arrive;
    for (Frame& frame : frames) {
      const bool gets_through = frame.rate == Rate::Mbit1 || frame.to == kRelayMac;
      world.bridge->sent(frame, 1500, gets_through);
      if (frame.bytes.size() >= kFirmwareChunk) ++sent[frame.to];
      if (gets_through) arrive.push_back(std::move(frame));
    }
    frames = std::move(arrive);
  };
  world.wake();
  CHECK_EQ(world.running.build, 2u);
  // 330 to 400 long ones, and 30 to 430. If it stays on its first way, 0 to 140 and 1500 to 2300
  CHECK(sent[kRelayMac] >= 250);
  CHECK(sent[kDeviceMac] <= 800);
}

TEST(a_device_asks_only_for_what_it_misses) {
  World world;
  Firmware big = build(2);
  big.size = 20000;
  world.release(big);
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  size_t sent = 0;
  size_t lost = 0;
  world.change_answer = [&](std::vector<Frame>& frames) {
    for (const Frame& frame : frames) sent += frame.bytes.size() > kFirmwareChunk;
    if (frames.size() < 5 || lost > sent / 5) return;
    frames.erase(frames.begin() + 1, frames.begin() + 3);
    lost += 2;
  };
  world.wake();
  CHECK_EQ(world.running.build, 2u);
  CHECK(world.chip.other == big.image());
  CHECK(lost >= 20);
  CHECK_EQ(sent, big.size / kFirmwareChunk + lost);
}

TEST(a_device_can_use_an_answer_that_comes_after_it_asked_again) {
  World world;
  Firmware big = build(2);
  big.size = 20000;
  world.release(big);
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  world.fetches.clear();
  // Each answer comes only with the next one
  std::vector<Frame> late;
  world.change_answer = [&](std::vector<Frame>& frames) {
    if (world.fetches.empty() || world.fetches.back().step != FetchStep::Data) return;
    if (frames.size() < 2) return;
    std::swap(frames, late);
  };
  world.wake();
  CHECK_EQ(world.running.build, 2u);
  CHECK(world.chip.other == big.image());
}

TEST(long_and_fast_frames_get_through_a_bad_radio) {
  for (const uint32_t seed : {1u, 2u, 3u, 4u, 5u, 6u}) {
    std::mt19937 random{seed};
    const auto lost = [&](double chance) {
      return std::uniform_real_distribution<>(0, 1)(random) < chance;
    };
    update_with(kAllWays, true, [&](std::vector<Frame>& frames) {
      std::vector<Frame> arrive;
      for (Frame& frame : frames) {
        if (lost(0.3)) continue;
        if (lost(0.1)) arrive.push_back(frame);
        arrive.push_back(std::move(frame));
      }
      if (lost(0.1)) std::reverse(arrive.begin(), arrive.end());
      frames = std::move(arrive);
    });
  }
}

// Runs an update with a relay near the device. Returns how many times the device asked for
// data, and how many answers went through the relay.
std::pair<int, int> update_near_a_relay(double direct_loss) {
  World world;
  Firmware big = build(2);
  big.size = 101300;
  world.release(big);
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  world.fetches.clear();
  world.has_relay = true;
  world.direct_loss = direct_loss;
  world.wake();
  CHECK_EQ(world.running.build, 2u);
  return {static_cast<int>(world.fetches.size()), world.relayed_answers};
}

TEST(an_update_does_not_use_a_relay_that_it_does_not_need) {
  const auto [fetches, relayed] = update_near_a_relay(0);
  CHECK(fetches >= 102);
  CHECK(fetches <= 120);
  CHECK(relayed <= 5);  // of the packets around the update
}

// With a weak signal, some packets still take the direct way. If the update went on there each
// time, it would take much longer.
TEST(an_update_stays_on_the_relay_if_the_bridge_is_too_far_away) {
  for (const double loss : {0.8, 0.9, 1.0}) {
    const auto [fetches, relayed] = update_near_a_relay(loss);
    CHECK(fetches <= 120);
    CHECK(relayed <= 540);
  }
}

TEST(an_update_gets_through_while_others_send_copies_of_its_packets) {
  World world;
  Firmware big = build(2);
  big.size = 101300;
  world.release(big);
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  world.has_relay = true;
  world.direct_loss = 0.5;
  world.strangers = 20;
  world.wake();
  CHECK_EQ(world.running.build, 2u);
}

TEST(a_relay_passes_on_long_and_fast_frames) {
  struct Case {
    bool says_so;   // that it passes on long frames
    bool does_so;
  };
  for (const Case relay : {Case{true, true}, Case{false, false}, Case{true, false}}) {
    World world;
    world.chip.takes_long_frames_ = true;
    world.bridge->can_send(kAllWays);
    Firmware big = build(2);
    big.size = 401300;
    world.release(big);
    world.wake();
    world.mqtt(kInstall, "INSTALL");
    world.add_relay(relay.says_so);
    world.relay_is_old = !relay.does_so;
    world.direct_loss = 1;
    bool all_fast = true;
    bool any_long = false;
    world.change_answer = [&](std::vector<Frame>& frames) {
      for (const Frame& frame : frames) {
        const Header header = *peek_header(frame.bytes);
        if (header.type != PacketType::Block || frame.to != kRelayMac) continue;
        if (frame.bytes.size() < 200) continue;  // no data in it yet
        any_long = any_long || frame.bytes.size() > kMaxFrame;
        all_fast = all_fast && frame.rate == Rate::Mbit11 && relay_rate(header) == Rate::Mbit11;
      }
    };
    world.fetches.clear();
    world.wake();
    CHECK_EQ(world.running.build, 2u);
    CHECK(all_fast);
    CHECK_EQ(any_long, relay.says_so);
    const auto count = [&](uint8_t ways) {
      return std::count_if(world.fetches.begin(), world.fetches.end(), [&](const Fetch& fetch) {
        return fetch.step == FetchStep::Data && fetch.ways == ways;
      });
    };
    if (relay.says_so && !relay.does_so) {
      CHECK(count(kAllWays) <= 30);
      CHECK(count(kFastRate) >= 350);
    } else {
      CHECK(count(kAllWays) >= 200);
      CHECK(count(kFastRate) <= 20);
    }
    CHECK_EQ(count(kLongChunks), 0);
    CHECK_EQ(count(0), 0);
  }
}

TEST(an_update_takes_a_relay_that_passes_on_long_frames_if_there_is_one) {
  World world;
  world.chip.takes_long_frames_ = true;
  world.bridge->can_send(kAllWays);
  Firmware big = build(2);
  big.size = 201300;
  world.release(big);
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  world.add_relay(true);
  world.has_slow_relay = true;
  world.direct_loss = 1;
  world.fetches.clear();
  world.wake();
  CHECK_EQ(world.running.build, 2u);
  CHECK(world.slow_answers <= 5);
  CHECK(world.fetches.size() <= 140);

  // But not if nothing gets through it
  Firmware next = build(3);
  next.size = 201300;
  world.release(next);
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  world.change_answer = [](std::vector<Frame>& frames) {
    for (Frame& frame : frames) {
      if (frame.to == kRelayMac) frame.to = kBridgeMac;
    }
  };
  world.wake();
  CHECK_EQ(world.running.build, 3u);
}

// The device doesn't know that the relay can't pass on the long frames that it asks for
TEST(an_update_gets_through_a_bad_relay_that_passes_on_no_long_frames) {
  for (const unsigned seed : {1, 2, 3}) {
    World world;
    world.random.seed(seed);
    world.chip.takes_long_frames_ = true;
    world.bridge->can_send(kAllWays);
    Firmware big = build(2);
    big.size = 101300;
    world.release(big);
    world.wake();
    world.mqtt(kInstall, "INSTALL");
    world.add_relay(false);
    world.relay_is_old = true;
    world.direct_loss = 1;
    world.loss = 0.1;
    world.wake();
    CHECK_EQ(world.running.build, 2u);
  }
}

TEST(an_update_goes_on_without_the_relay_if_that_loses_power) {
  World world;
  Firmware big = build(2);
  big.size = 101300;
  world.release(big);
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  world.fetches.clear();
  world.has_relay = true;
  world.direct_loss = 1;
  world.change_answer = [&](std::vector<Frame>&) {
    if (world.fetches.empty() || world.fetches.back().value < big.size / 2) return;
    world.has_relay = false;
    world.direct_loss = 0;
  };
  world.wake();
  CHECK_EQ(world.running.build, 2u);
  const auto starts = std::count_if(world.fetches.begin(), world.fetches.end(), [](const Fetch& f) {
    return f.step == FetchStep::Data && f.value == 0;
  });
  CHECK(starts <= 5);  // it didn't start again
}

// Such as a relay that can't keep up, or two relays that both pass the frames on
TEST(an_update_gets_through_if_the_frames_of_an_answer_do_not_all_come_in_order) {
  using Frames = std::vector<Frame>;
  const auto update = [](std::function<void(Frames&)> change_answer) {
    World world;
    Firmware big = build(2);
    big.size = 50100;
    world.release(big);
    world.wake();
    world.mqtt(kInstall, "INSTALL");
    world.change_answer = std::move(change_answer);
    world.fetches.clear();
    const uint64_t start = world.now;
    world.wake();
    CHECK_EQ(world.running.build, 2u);
    CHECK(world.chip.other == big.image());
    CHECK(world.now - start < 120000);
    return world.fetches;
  };
  const auto drop = [](Frames& frames, size_t i) {
    if (i < frames.size()) frames.erase(frames.begin() + i);
  };

  for (const size_t most : {1u, 2u, 3u, 4u}) {
    const std::vector<Fetch> fetches = update([&](Frames& frames) {
      if (frames.size() > most) frames.erase(frames.begin() + most, frames.end());
    });
    // It mostly asks for what gets through
    const auto too_many = std::count_if(fetches.begin(), fetches.end(),
                                        [&](const Fetch& fetch) { return fetch.chunks > most; });
    CHECK(static_cast<size_t>(too_many) < fetches.size() / 3);
  }
  update([&](Frames& frames) { if (frames.size() > 1) drop(frames, 0); });
  // Not even the first one of several
  update([](Frames& frames) { if (frames.size() > 1) frames.clear(); });
  update([&](Frames& frames) { drop(frames, 2); });
  update([](Frames& frames) {
    const Frames copies = frames;
    frames.insert(frames.end(), copies.begin(), copies.end());
  });
  update([](Frames& frames) {
    if (frames.size() > 2) std::swap(frames[1], frames[2]);
  });
  update([](Frames& frames) { std::reverse(frames.begin(), frames.end()); });
}

TEST(a_device_refuses_what_its_owner_did_not_sign) {
  const Signer stranger;
  World world;
  world.release(build(2), stranger);
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  world.wake();
  CHECK_EQ(world.running.build, 1u);
  CHECK(world.chip.other.empty());
  CHECK(world.status_has("not signed with the key"));
  CHECK(world.status_has("\"in_progress\":false"));

  // It does not try again by itself.
  const int before = world.frames;
  world.wake();
  CHECK(world.frames - before < 5);
}

TEST(a_device_never_goes_back_to_an_older_build) {
  World world;
  world.running = build(5);
  world.wake();
  const Firmware old = build(4);
  world.release(old);
  world.wake();
  CHECK(world.status_has("\"latest_version\":\"1.1.0 (build 5)\""));
  world.mqtt(kInstall, "INSTALL");
  CHECK(world.status_has("\"in_progress\":false"));

  // Not even if the broker lies about the number.
  Manifest lie = old.manifest();
  lie.build = 6;
  world.publish(manifest_topic("remote"), text(*encode(lie)));
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  world.wake();
  CHECK_EQ(world.running.build, 5u);
  CHECK(world.status_has("not signed with the key"));
}

TEST(a_changed_or_missing_block_stops_the_update) {
  World world;
  world.release(build(2));
  world.retained[block_topic("remote", 2, 3)][100] ^= 1;
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  world.wake();
  CHECK_EQ(world.running.build, 1u);
  CHECK(!world.chip.other_first);
  CHECK(world.status_has("is damaged"));

  world.retained.erase(block_topic("remote", 2, 1));
  world.mqtt(kInstall, "INSTALL");
  world.wake();
  CHECK_EQ(world.running.build, 1u);
  CHECK(world.status_has("is missing"));

  world.release(build(2));
  world.mqtt(kInstall, "INSTALL");
  world.wake();
  CHECK_EQ(world.running.build, 2u);
}

TEST(a_firmware_that_cannot_reach_the_bridge_is_taken_back) {
  for (const bool awake : {false, true}) {
    World world;
    world.stays_awake = awake;
    Firmware broken = build(2);
    broken.works = false;
    world.release(broken);
    world.start();
    world.driver->set(world.sensor, 2);
    world.settle(3000);
    world.mqtt(kInstall, "INSTALL");
    if (awake) {
      world.settle(8 * 60 * 1000);
    } else {
      for (int i = 0; i < 3; ++i) world.wake();
    }
    CHECK_EQ(world.running.build, 1u);
    CHECK(world.status_has("went back to the old one"));
    CHECK(world.status_has("\"in_progress\":false"));
    CHECK(world.chip.flash.paired);

    world.release(build(3));
    world.settle(1000);
    world.mqtt(kInstall, "INSTALL");
    awake ? world.settle(60000) : (world.wake(), world.wake());
    CHECK_EQ(world.running.build, 3u);
  }
}

TEST(a_device_gives_up_after_three_lost_connections) {
  World world;
  Firmware big = build(2);
  big.size = 100000;
  world.release(big);
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  int wakes = 0;
  while (world.status_has("\"in_progress\":true") && ++wakes < 40) {
    world.now += 60000;
    world.start(WakeReason::Timer);
    world.driver->set(world.sensor, wakes);
    world.settle(100);
    world.in_range = false;
    world.settle();
    world.in_range = true;
  }
  CHECK(world.status_has("lost the connection 3 times in a row"));
  CHECK_EQ(world.running.build, 1u);
  world.mqtt(kInstall, "INSTALL");
  for (int i = 0; i < 10 && world.running.build == 1; ++i) world.wake();
  CHECK_EQ(world.running.build, 2u);
}

TEST(an_update_goes_on_where_it_stopped_when_the_connection_was_lost) {
  World world;
  world.stays_awake = true;
  world.start();
  world.settle(5000);
  Firmware big = build(2);
  big.size = 400000;
  world.release(big);
  world.settle(1000);
  world.fetches.clear();
  world.mqtt(kInstall, "INSTALL");
  const auto reached = [&] { return world.fetches.empty() ? 0 : world.fetches.back().value; };
  for (uint32_t part = 1; part <= 5; ++part) {  // the bridge allows 3 tries without progress
    for (int i = 0; i < 6000 && reached() < part * 60000; ++i) world.settle(10);
    CHECK(reached() >= part * 60000);
    CHECK_EQ(world.running.build, 1u);
    world.in_range = false;
    world.settle(5000);
    world.in_range = true;
  }
  world.settle(60000);
  CHECK_EQ(world.running.build, 2u);
  uint32_t end = 0;
  for (const Fetch& fetch : world.fetches) {
    if (fetch.step != FetchStep::Data) continue;
    CHECK(fetch.value >= end);
    end = fetch.value;
  }
}

TEST(a_bridge_restart_ends_an_update_without_harm) {
  World world;
  world.stays_awake = true;
  world.start();
  world.settle(3000);
  Firmware big = build(2);
  big.size = 100000;
  world.release(big);
  world.settle(1000);
  world.mqtt(kInstall, "INSTALL");
  world.settle(200);
  CHECK(world.status_has("\"in_progress\":true"));
  world.start_bridge();
  world.settle(120000);
  CHECK_EQ(world.running.build, 1u);
  CHECK(!world.driver->idle() || !world.chip.other_first);
  world.mqtt(kInstall, "INSTALL");
  world.settle(60000);
  // This bridge has lost its devices, as it has no flash in this test.
  CHECK_EQ(world.running.build, 1u);
}

TEST(forgetting_a_device_ends_its_update) {
  World world;
  world.stays_awake = true;
  world.start();
  world.settle(5000);
  Firmware big = build(2);
  big.size = 240000;
  world.release(big);
  world.settle(1000);
  world.mqtt(kInstall, "INSTALL");
  world.settle(400);
  CHECK(!world.chip.other.empty());
  world.mqtt("espnow2mqtt/246f28a1b2c3/set/e2m_forget", "PRESS");
  world.settle(10000);
  CHECK(!world.chip.flash.paired);
  CHECK(!world.chip.other_first);
  CHECK_EQ(world.running.build, 1u);
  for (const std::string& topic : world.subscribed) CHECK(!parse_firmware_topic(topic));

  // Paired again, it can still get it.
  world.mqtt("espnow2mqtt/bridge/set/permit_join", "ON");
  world.settle(30000);
  CHECK(world.chip.flash.paired);
  world.mqtt(kInstall, "INSTALL");
  world.settle(120000);
  CHECK_EQ(world.running.build, 2u);
}

TEST(a_newer_release_replaces_the_one_that_is_on_its_way) {
  World world;
  world.stays_awake = true;
  world.start();
  world.settle(5000);
  Firmware big = build(2);
  big.size = 240000;
  world.release(big);
  world.settle(1000);
  world.mqtt(kInstall, "INSTALL");
  world.settle(400);
  CHECK(!world.chip.other.empty());
  world.release(build(3, "1.2.0"));
  world.settle(120000);
  CHECK_EQ(world.running.build, 3u);
  CHECK(!world.chip.on_trial);
  // Nothing of the first one is left to wait for
  for (const std::string& topic : world.subscribed) {
    if (const auto firmware = parse_firmware_topic(topic)) CHECK(!firmware->build);
  }
}

TEST(a_release_that_is_taken_back_ends_the_update) {
  World world;
  world.stays_awake = true;
  world.start();
  world.settle(5000);
  Firmware big = build(2);
  big.size = 240000;
  world.release(big);
  world.settle(1000);
  world.mqtt(kInstall, "INSTALL");
  world.settle(400);
  CHECK(world.status_has("\"in_progress\":true"));
  world.publish(manifest_topic("remote"), "");
  world.settle(60000);
  CHECK_EQ(world.running.build, 1u);
  CHECK(world.status_has("\"in_progress\":false"));

  world.publish(manifest_topic("remote"), "not a manifest");
  world.settle(5000);
  CHECK(world.status_has("\"in_progress\":false"));
  CHECK_EQ(world.running.build, 1u);
}

TEST(an_update_continues_after_the_broker_was_away) {
  World world;
  world.stays_awake = true;
  world.start();
  world.settle(5000);
  Firmware big = build(2);
  big.size = 240000;
  world.release(big);
  world.settle(1000);
  world.mqtt(kInstall, "INSTALL");
  world.settle(400);
  const size_t before = world.chip.other.size();
  CHECK(before > 0);

  world.disconnect();
  world.settle(3000);
  CHECK(world.chip.other.size() < big.size);
  world.connect();
  world.settle(120000);
  CHECK_EQ(world.running.build, 2u);
}

TEST(a_new_firmware_stays_if_the_broker_is_away_at_its_first_start) {
  for (const bool awake : {false, true}) {
    World world;
    world.stays_awake = awake;
    world.release(build(2));
    world.start();
    world.settle(3000);
    world.mqtt(kInstall, "INSTALL");
    if (!awake) {
      while (!world.to_bridge.empty()) world.deliver();
      world.now += 60000;
      world.start(WakeReason::Timer);
      world.driver->set(world.sensor, 2);
    }
    for (int i = 0; i < 10000 && !world.chip.restarting; ++i) {
      if (!awake) world.driver->sleep({60000, {}});
      world.step();
    }
    REQUIRE(world.chip.restarting && world.chip.other_first);

    world.disconnect();
    if (awake) {
      world.settle(8 * 60 * 1000);
    } else {
      world.settle();
      for (int i = 0; i < 3; ++i) world.wake();
    }
    CHECK_EQ(world.running.build, 2u);
    CHECK(!world.chip.on_trial);

    world.connect();
    awake ? world.settle(60000) : (world.wake(), world.wake());
    CHECK(world.status_has("\"installed_version\":\"1.1.0 (build 2)\""));
    CHECK(world.status_has("\"in_progress\":false"));
  }
}

TEST(a_device_without_room_says_so) {
  World world;
  world.chip.broken = UpdateProblem::NoRoom;
  world.release(build(2));
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  world.wake();
  CHECK_EQ(world.running.build, 1u);
  CHECK(world.status_has("no room"));
}

TEST(a_chip_that_needs_a_reset_says_how) {
  World world;
  world.chip.broken = UpdateProblem::NeedsReset;
  world.release(build(2));
  world.wake();
  world.mqtt(kInstall, "INSTALL");
  world.wake();
  CHECK_EQ(world.running.build, 1u);
  CHECK(world.status_has("Press RST on the board"));
}

TEST(a_chip_that_can_not_update_says_so_at_the_start) {
  World world;
  world.chip.updatable = false;
  world.chip.logs.clear();
  world.start();
  CHECK(!world.driver->set(world.sensor, 1));
  REQUIRE(!world.chip.logs.empty());
  CHECK(world.chip.logs[0].find("this chip can't") != std::string::npos);
}

TEST(a_chip_without_a_way_back_updates_only_if_the_user_accepts_that) {
  World world;
  world.chip.way_back = false;
  world.chip.logs.clear();
  world.start();
  CHECK(!world.driver->set(world.sensor, 1));
  REQUIRE(!world.chip.logs.empty());
  CHECK(world.chip.logs[0].find("USB cable") != std::string::npos);
  CHECK(world.chip.logs[0].find("accept_update_risk") != std::string::npos);

  world.accepts_risk = true;
  world.wake();
  CHECK(world.status_has("\"release_summary\":\"\""));
  world.release(build(2));
  world.wake();
  CHECK(world.status_has("can't go back to its old firmware"));
  world.mqtt(kInstall, "INSTALL");
  world.wake();
  world.wake();
  CHECK_EQ(world.running.build, 2u);
  CHECK(world.status_has("\"installed_version\":\"1.1.0 (build 2)\""));
  CHECK(world.status_has("\"in_progress\":false"));
  CHECK(world.status_has("\"release_summary\":\"\""));
}

TEST(a_wrong_key_or_product_is_found_before_the_start) {
  World world;
  world.trusted = SigningKey{};
  world.chip.logs.clear();
  world.running.product = "Not a product";
  world.start();
  CHECK(!world.driver->set(world.sensor, 1));
  REQUIRE(!world.chip.logs.empty());
  CHECK(world.chip.logs[0].find("tools/ota.py") != std::string::npos);
}

// Two devices with the same firmware, driven by hand because World has only one.
TEST(several_updates_wait_for_each_other) {
  Description d = rig::hall_node();
  d.product = "remote";
  d.build = 1;
  rig::Device first = rig::hall_device(), second = rig::other_device();
  first.set(d);
  second.set(d);
  Bridge bridge = rig::bridge_with({first, second});
  rig::describe(bridge, first);
  rig::describe(bridge, second);
  bridge.on_mqtt_message(manifest_topic("remote"), text(*encode(build(2).manifest(owner()))),
                         rig::kNow);
  auto offered = [&](rig::Device& device, uint64_t now = rig::kNow) {
    Result<rig::Answer> answer = rig::opened(device, rig::receive(bridge, device.report({}), now));
    CHECK(answer.ok());
    return answer.ok() && answer->ack().update_waiting;
  };
  CHECK(!offered(first));
  for (const rig::Device& device : {first, second}) {
    bridge.on_mqtt_message("espnow2mqtt/" + mac_text(device.mac) + "/set/e2m_update", "INSTALL",
                           rig::kNow);
  }
  CHECK(offered(first));
  CHECK(offered(second));

  rig::receive(bridge, first.frame(PacketType::Fetch, Fetch{}));
  CHECK(offered(first));
  CHECK(!offered(second));
  rig::receive(bridge, first.frame(PacketType::Fetch, Fetch{FetchStep::Done, 2, 0}));
  CHECK(!offered(first));
  CHECK(offered(second));

  // One that goes away in the middle doesn't hold up the others
  bridge.on_mqtt_message("espnow2mqtt/" + mac_text(first.mac) + "/set/e2m_update", "INSTALL",
                         rig::kNow);
  rig::receive(bridge, first.frame(PacketType::Fetch, Fetch{}));
  CHECK(!offered(second));
  const uint64_t later = rig::kNow + 5 * 60 * 1000;
  bridge.tick(later);
  CHECK(offered(second, later));
}

TEST(a_bridge_sends_no_more_chunks_than_a_device_asked_for) {
  Description d = rig::hall_node();
  d.product = "remote";
  d.build = 1;
  rig::Device device = rig::hall_device();
  device.set(d);
  Bridge bridge = rig::bridge_with({device});
  rig::describe(bridge, device);
  const Firmware firmware = build(2);
  const Bytes image = firmware.image();
  const auto from_broker = [&](const std::string& topic, const std::string& payload) {
    bridge.on_mqtt_message(topic, payload, rig::kNow);
  };
  const auto fetch = [&](const Fetch& wanted) {
    std::vector<Block> blocks;
    for (const Frame& frame : rig::receive(bridge, device.frame(PacketType::Fetch, wanted)).send) {
      const Result<Packet> packet = open(device.key, frame.bytes);
      CHECK(packet.ok());
      if (packet && packet->header.type == PacketType::Block) blocks.push_back(*decode_block(packet->payload));
    }
    return blocks;
  };
  from_broker(manifest_topic("remote"), text(*encode(firmware.manifest())));
  from_broker("espnow2mqtt/" + mac_text(device.mac) + "/set/e2m_update", "INSTALL");

  std::vector<Block> blocks = fetch(Fetch{});
  REQUIRE(blocks.size() == 1);
  CHECK_EQ(blocks[0].offset, uint32_t{kMaxChunksPerFetch});  // so the device knows that it can ask for more
  CHECK_EQ(fetch(Fetch{FetchStep::Data, 2, 0, 5}).size(), 1u);  // the data isn't there yet
  for (uint32_t i = 0; i < 5; ++i) {
    const ByteView block = ByteView(image).skip(i * kFirmwareBlock).first(kFirmwareBlock);
    from_broker(block_topic("remote", 2, i), std::string(block.begin(), block.end()));
    for (const auto& [offset, chunks, expected] :
         {std::tuple{0u, 1, 1u}, {200u, 5, 5u}, {200u, 255, 5u}, {1600u, 5, 2u}}) {
      const uint32_t start = i * kFirmwareBlock + offset;
      const uint32_t left = start < image.size() ? (image.size() - start + 199) / 200 : 0;
      blocks = fetch(Fetch{FetchStep::Data, 2, start, static_cast<uint8_t>(chunks)});
      CHECK_EQ(blocks.size(), size_t{std::min(expected, left)});
      for (uint32_t n = 0; n < blocks.size(); ++n) {
        const ByteView data = ByteView(image).skip(start + n * 200).first(200);
        CHECK_EQ(blocks[n].offset, start + n * 200);
        CHECK(blocks[n].data == Bytes(data.begin(), data.end()));
      }
    }
  }
}
