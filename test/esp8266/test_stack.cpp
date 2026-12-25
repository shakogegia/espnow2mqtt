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
#include "espnow2mqtt/pairing.h"

using namespace e2m;

namespace {

// The rest of the 4 KB is for what isn't measured here: ESPHome's part of setup()
// with 0.7 KB, interrupts, and the handlers of the sketch.
constexpr size_t kMaxStack = 2700;

const Mac kDeviceMac = {0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc3};
const Mac kBridgeMac = {0x34, 0x85, 0x18, 0x0d, 0x0e, 0x0f};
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
  void restart() override { check::fail(__FILE__, __LINE__, "restart"); }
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
  bool forget = false;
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
    port.heard.push_back(type == PacketType::PairResp ? *frame_plain(header, payload)
                                                     : *seal(key, header, payload));
  }

  void answer(const Bytes& frame) {
    const Result<Header> header = peek_header(frame);
    REQUIRE_OK(header);
    if (header->type == PacketType::PairReq) {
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
    } else if (header->type == PacketType::Hello && !commands.empty()) {
      return answer(PacketType::Set, header->seq.epoch,
                    *encode(Set{ack, Seq{9, ++batch}, std::exchange(commands, {})}));
    } else if (header->type == PacketType::Hello) {
      const size_t asked = decode_hello(packet->payload)->paths.size();
      const std::vector<std::optional<std::string>> values(asked, "above_horizon");
      return answer(PacketType::State, header->seq.epoch, encode(State{ack, values}));
    }
    answer(PacketType::Ack, header->seq.epoch, encode(ack));
  }

  void run(const char* what, int loops = 60) {
    size_t most = 0;
    for (int i = 0; i < loops; ++i) {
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

  rig.forget = true;
  rig.device->set(rig.sensor, 1);
  rig.run("loop() when it is forgotten", 3);
  CHECK(!rig.device->paired());
}
