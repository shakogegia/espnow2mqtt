// How much stack a device needs. An ESP8266 has 4 KB for a sketch and everything it
// calls, and a device that needs more restarts all the time. The compiler is the real
// one, so the frames of the functions are too.

#include <cstdio>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <utility>

#include "check.h"
#include "espnow2mqtt/device_driver.h"
#include "espnow2mqtt/esp8266_update.h"
#include "espnow2mqtt/pairing.h"

using namespace e2m;

namespace {

// The rest of the 4 KB is for what isn't measured here: ESPHome's part of setup()
// with 0.7 KB, interrupts, and the handlers of the sketch.
constexpr size_t kMaxStack = 2700;

const Mac kDeviceMac = {0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc3};
const Mac kBridgeMac = {0x34, 0x85, 0x18, 0x0d, 0x0e, 0x0f};
// A new firmware as small as one can be, signed with a key that nobody kept.
constexpr uint32_t kFirmwareSize = 4500;
constexpr uint32_t kFirmwareCrc = 0xc50895d9;
const Updates kUpdates = {"e2m-firmware-1", "kitchen", "1.0.0",
                          "BOaEoh8yNKNf91/eE1vdPX08f1Fb3I1cE1eMFV0oWyocaRkVlXVZowzvflSQ"
                          "6STCvDHmDlMqkFkL54TGq85AVQU=",
                          1};
const Bytes kManifest = check::hex(
    "65326d2d6669726d776172652d31076b69746368656e05322e302e3002000000"
    "94110000286489387965a802dcceb86a59a4d2e761da491a244ee725f07a100a"
    "1d03870c0ec9e03ffef3ffe72d607336eaaefc27c8da6a0ce25506ebac2dd151"
    "f1833c9903d2fa29f9cf4cde2b54cca7bb968f760090a8800b96fb119fc8c314"
    "275a70f9");

uint8_t firmware_byte(uint32_t at) {
  if (at == 0 || at == 4096) return 0xe9;
  if (at == 3) return 0x40;
  if (at >= 4112 && at < 4116) return static_cast<uint8_t>(kFirmwareSize >> 8 * (at - 4112));
  if (at >= 4116 && at < 4120) return static_cast<uint8_t>(kFirmwareCrc >> 8 * (at - 4116));
  return static_cast<uint8_t>(at);
}

// Has room for the new firmware behind an old one of one sector.
struct Flash final : Esp8266Flash {
  Bytes bytes = Bytes(3 * kSector);
  Flash() { bytes[3] = 0x40; }
  bool read(uint32_t at, uint8_t* out, size_t size) override {
    std::copy_n(bytes.begin() + at, size, out);
    return true;
  }
  bool write(uint32_t at, const uint8_t* data, size_t size) override {
    std::copy_n(data, size, bytes.begin() + at);
    return true;
  }
  bool erase(uint32_t) override { return true; }
};

constexpr size_t kPainted = 3000;  // words
constexpr uint32_t kPaint = 0xfeefeffe;

[[gnu::noinline]] size_t stack_of(const std::function<void()>& run) {
  uint32_t* sp;
  asm volatile("mov %0, a1" : "=r"(sp));
  volatile uint32_t* const end = sp - kPainted;
  for (volatile uint32_t* word = end; word != sp; ++word) *word = kPaint;
  run();
  size_t untouched = 0;
  while (untouched < kPainted && end[untouched] == kPaint) ++untouched;
  return (kPainted - untouched) * sizeof(uint32_t);
}

struct Port final : DevicePort {
  uint64_t now = 100;
  WakeReason reason = WakeReason::Reset;
  DeviceFlash flash;
  DeviceRtc rtc;
  std::deque<Bytes> sent;
  std::deque<Bytes> heard;
  Flash chip;
  Esp8266Update update{chip};
  bool restarted = false;

  Mac mac() override { return kDeviceMac; }
  uint64_t now_ms() override { return now; }
  WakeReason wake_reason() override { return reason; }
  DeviceRtc take_rtc() override { return std::exchange(rtc, DeviceRtc{}); }
  void keep_rtc(const DeviceRtc& next) override { rtc = next; }
  std::optional<DeviceFlash> load() override { return flash; }
  bool save(const DeviceFlash& next) override {
    flash = next;
    return true;
  }
  bool start_radio(bool) override { return true; }
  void stop_radio() override {}
  void set_channel(uint8_t) override {}
  void send(const Frame& frame) override { sent.push_back(frame.bytes); }
  std::optional<HeardFrame> receive() override {
    if (heard.empty()) return std::nullopt;
    HeardFrame frame{kBridgeMac, std::move(heard.front())};
    heard.pop_front();
    return frame;
  }
  void deep_sleep(const Sleep&) override {}
  bool can_update() override { return true; }
  bool keeps_old_firmware() override { return false; }
  std::optional<UpdateProblem> store_firmware(const FirmwarePart& part) override {
    return update.store(part, Flash::kSector, 3 * Flash::kSector);
  }
  void restart() override { restarted = true; }
  void log(const char*) override {}
};

Entity entity(EntityKind kind, const char* key, std::vector<std::string> options = {}) {
  Entity e;
  e.kind = kind;
  e.key = key;
  e.name = key;
  e.options = std::move(options);
  return e;
}

// A device, and a bridge that answers by hand.
struct Rig {
  Port port;
  std::unique_ptr<DeviceDriver> device;
  KeyPair bridge_keys = *generate_key_pair();
  Key key{};
  uint32_t counter = 0;
  uint32_t batch = 0;
  std::vector<ReportItem> commands;  // for the next Hello
  bool only_old = false;  // the bridge doesn't know CodePairReq
  bool forget = false;
  bool update = false;
  uint8_t sensor = 0, button = 0, light = 0;
  int obeyed = 0, states = 0, paired = 0;

  void measure(const char* what, const std::function<void()>& run) {
    const size_t size = stack_of(run);
    std::printf("%5u bytes of stack: %s\n", static_cast<unsigned>(size), what);
    CHECK(size <= kMaxStack);
  }

  void start(WakeReason reason, const char* what) {
    port.reason = reason;
    DeviceOptions options;
    options.name = "ESP-NOW ESP8266";
    options.model = "ESP8266";
    options.sw_version = "2026.12.2";
    options.pairing_code = "kitchen";
    options.stays_awake = true;
    options.updates = &kUpdates;
    options.accept_update_risk = true;
    device = std::make_unique<DeviceDriver>(port, options);
    // As ESPHome's logger does it
    device->on_log([](const char* text) {
      static char line[256];
      std::snprintf(line, sizeof line, "[%s:%03u]: %s", "espnow2mqtt_device", 263u, text);
    });
    device->on_notice([this](Notice notice) { paired += notice == Notice::Paired; });
    sensor = device->add(entity(EntityKind::Sensor, "supply_voltage"));
    button = device->add(entity(EntityKind::Event, "flash_button", {"press", "hold"}));
    device->add(entity(EntityKind::Switch, "led"), [this](const Value&) { ++obeyed; });
    light = device->add(entity(EntityKind::Text, "message"), [this](const Value&) { ++obeyed; });
    device->watch("sun.sun", [this](const std::optional<std::string>&) { ++states; });
    measure(what, [this] { CHECK(device->begin()); });
  }

  void answer(PacketType type, uint32_t epoch, const Bytes& payload) {
    const Header header{type, kBridgeMac, Seq{9, counter++}, epoch, 0, kTtl};
    const bool plain = packet_info(type).framing == Framing::Plain;
    port.heard.push_back(plain ? *frame_plain(header, payload)
                                                     : *seal(key, header, payload));
  }

  void answer(const Bytes& frame) {
    const Result<Header> header = peek_header(frame);
    REQUIRE_OK(header);
    if (header->type == PacketType::CodePairReq) {
      if (only_old) return;
      const CodePairReq request = *decode_code_pair_req(open_plain(frame)->payload);
      const KeyPair own = *code_key_pair("kitchen", request.session, kDeviceMac);
      const CodePairingResult result = *derive_code_pairing(
          *shared_secret(own.private_key, request.device), request, own.public_key, kBridgeMac);
      key = result.key;
      return answer(PacketType::CodePairResp, header->seq.epoch,
                    encode(CodePairResp{request.device, own.public_key, result.confirm}));
    }
    if (header->type == PacketType::PairReq) {
      if (!only_old) return;
      const PublicKey device_key = *decode_pair_req(open_plain(frame)->payload);
      const PairingResult result = *derive_pairing(
          *shared_secret(bridge_keys.private_key, device_key),
          PairingTranscript{device_key, bridge_keys.public_key, kDeviceMac, kBridgeMac, "kitchen"});
      key = result.key;
      return answer(PacketType::PairResp, header->seq.epoch,
                    encode(PairResp{device_key, bridge_keys.public_key, result.confirm}));
    }
    const Result<Packet> packet = open(key, frame);
    REQUIRE_OK(packet);
    Ack ack{header->seq.counter};
    if (header->peer_epoch != 9) {
      ack.resync = true;
    } else if (forget) {
      ack.forgotten = true;
    } else if (header->type == PacketType::Fetch) {
      const Fetch fetch = *decode_fetch(packet->payload);
      Block block{ack, fetch.value, {}};
      if (fetch.step == FetchStep::Manifest) block.data = kManifest;
      if (fetch.step == FetchStep::Data) {
        for (uint32_t at = fetch.value; at < kFirmwareSize && block.data.size() < kFirmwareChunk; ++at) {
          block.data.push_back(firmware_byte(at));
        }
      }
      if (!block.data.empty()) return answer(PacketType::Block, header->seq.epoch, encode(block));
    } else if (header->type == PacketType::Hello && !commands.empty()) {
      return answer(PacketType::Set, header->seq.epoch,
                    *encode(Set{ack, Seq{9, ++batch}, std::exchange(commands, {})}));
    } else if (header->type == PacketType::Hello) {
      const size_t asked = decode_hello(packet->payload)->paths.size();
      const std::vector<std::optional<std::string>> values(asked, "above_horizon");
      return answer(PacketType::State, header->seq.epoch, encode(State{ack, values}));
    }
    ack.update_waiting = update;
    answer(PacketType::Ack, header->seq.epoch, encode(ack));
  }

  void run(const char* what, int loops = 60) {
    size_t most = 0;
    for (int i = 0; i < loops; ++i) {
      if (port.restarted) break;
      most = std::max(most, stack_of([this] { device->loop(); }));
      port.now += 5;
      while (!port.sent.empty()) {
        answer(port.sent.front());
        port.sent.pop_front();
      }
    }
    std::printf("%5u bytes of stack: %s\n", static_cast<unsigned>(most), what);
    CHECK(most <= kMaxStack);
  }
};

}  // namespace

TEST(a_device_fits_on_the_stack_of_an_esp8266) {
  Rig rig;
  rig.start(WakeReason::Reset, "begin() of a new device");
  rig.run("loop() while it pairs");
  CHECK_EQ(rig.paired, 1);
  CHECK(rig.device->paired());
  CHECK(rig.states > 0);

  rig.measure("set()", [&] { CHECK(rig.device->set(rig.sensor, 3.3f)); });
  rig.measure("fire()", [&] { CHECK(rig.device->fire(rig.button, "press")); });
  rig.measure("call()", [&] {
    Call call;
    call.action = "light.turn_on";
    call.entity_id = "light.desk";
    CHECK(rig.device->call(call));
  });
  rig.run("loop() while it reports");
  CHECK(rig.device->idle());

  for (uint8_t id = 3; id <= 4; ++id) {
    rig.commands.push_back(ReportItem{id, id == 3 ? Value(true) : Value(std::string(60, 'x'))});
  }
  rig.answer(PacketType::Ack, rig.port.flash.epoch, encode(Ack{0, false, false, false, true}));
  rig.port.now += 2000;
  rig.run("loop() with commands");
  CHECK_EQ(rig.obeyed, 2);

  rig.measure("suspend()", [&] { rig.device->suspend(); });
  rig.start(WakeReason::Timer, "begin() after deep sleep");
  rig.run("loop() after deep sleep");
  rig.start(WakeReason::Reset, "begin() of a paired device");
  rig.run("loop() of a paired device");
  rig.measure("pair() again", [&] { rig.device->pair(); });
  rig.run("loop() while it pairs again");
  CHECK_EQ(rig.paired, 2);
  rig.only_old = true;
  rig.device->pair();
  rig.run("loop() while it pairs with an old bridge", 1000);
  CHECK_EQ(rig.paired, 3);

  rig.update = true;
  rig.device->set(rig.sensor, 2);
  rig.run("loop() while it gets a new firmware", 400);
  CHECK(rig.port.restarted);
  rig.update = rig.port.restarted = false;
  rig.start(WakeReason::Reset, "begin() after the update");

  rig.forget = true;
  rig.device->set(rig.sensor, 1);
  rig.run("loop() when it is forgotten", 10);
  CHECK(!rig.device->paired());
  CHECK(!rig.port.restarted);
}
