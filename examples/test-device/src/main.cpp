// Tests the bridge from a real radio. Every 10 seconds it reports its uptime
// and chip temperature. The BOOT button sends an event.
//
// If you erase the flash, set a new key here and on the bridge. The epoch
// starts again at 1, and the bridge refuses it as a replay.

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_timer.h>
#include <esp_wifi.h>

#include <algorithm>
#include <atomic>
#include <iterator>
#include <optional>

#include "espnow2mqtt/description.h"
#include "espnow2mqtt/discovery.h"
#include "espnow2mqtt/protocol.h"
#include "espnow2mqtt/replay.h"
#include "espnow2mqtt/report.h"
#include "secrets.h"

using namespace e2m;

void not_a_hex_digit();  // not constexpr, so a bad key in secrets.h does not compile

namespace {

constexpr uint8_t kBootButton = 9;
constexpr int64_t kButtonPollUs = 5000;
constexpr uint32_t kReportIntervalMs = 10000;
constexpr uint32_t kAckTimeoutMs = 100;
constexpr uint32_t kScanPauseMs = 5000;
constexpr int kTriesOnKnownChannel = 4;
constexpr int kTriesPerScannedChannel = 2;
constexpr uint8_t kTtl = 2;
constexpr Mac kBroadcast = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};

// Most routers use 1, 6 or 11. A radio also hears the channels next to its own,
// only weakly, so trying these first avoids settling on a neighbour.
constexpr uint8_t kChannels[] = {1, 6, 11, 2, 3, 4, 5, 7, 8, 9, 10, 12, 13};

enum EntityId : uint8_t { kUptime = 1, kTemperature = 2, kButton = 3 };

constexpr uint8_t hex_digit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  not_a_hex_digit();
  return 0;
}

constexpr Key parse_key(const char* hex) {
  Key key{};
  for (size_t i = 0; i < key.bytes.size(); ++i) {
    key.bytes[i] = hex_digit(hex[2 * i]) << 4 | hex_digit(hex[2 * i + 1]);
  }
  return key;
}

static_assert(sizeof kDeviceKeyHex == 33, "the key in secrets.h must have 32 hex digits");
constexpr Key kKey = parse_key(kDeviceKeyHex);

struct RadioFrame {
  Mac source;
  uint8_t size;
  uint8_t data[kMaxFrame];
};

struct BridgeLink {
  uint8_t channel;
  Mac address;
};

QueueHandle_t radio_frames;
std::atomic<uint32_t> presses{0};

Mac own_mac;
std::optional<SeqCounter> own_seq;
ReplayGuard bridge_seq;
std::optional<BridgeLink> bridge;

uint16_t desc_hash;
std::vector<Bytes> describe_payloads;

[[noreturn]] void halt(const char* reason) {
  for (;;) {
    Serial.printf("STOPPED: %s\n", reason);
    delay(10000);
  }
}

template <class T>
T must(Result<T> result, const char* what) {
  if (result) return std::move(*result);
  Serial.printf("%s: %s\n", what, error_name(result.error()));
  halt(what);
}

void must(esp_err_t err, const char* what) {
  if (err == ESP_OK) return;
  Serial.printf("%s: %s\n", what, esp_err_to_name(err));
  halt(what);
}

// Runs in the Wi-Fi task.
void on_radio_frame(const esp_now_recv_info_t* info, const uint8_t* data, int size) {
  if (size < 0 || static_cast<size_t>(size) > kMaxFrame) return;
  RadioFrame frame;
  std::copy_n(info->src_addr, frame.source.size(), frame.source.begin());
  frame.size = size;
  std::copy_n(data, size, frame.data);
  xQueueSend(radio_frames, &frame, 0);
}

// Runs in the timer task. Counts a press after 7 low reads in a row, 35 ms.
void poll_button(void*) {
  static uint8_t reads = 0xff;
  reads = reads << 1 | digitalRead(kBootButton);
  if (reads == 0x80) ++presses;
}

Description describe_device() {
  Entity uptime;
  uptime.id = kUptime;
  uptime.key = "uptime";
  uptime.name = "Uptime";
  uptime.unit = "s";
  uptime.device_class = "duration";
  uptime.state_class = "total_increasing";
  uptime.entity_category = "diagnostic";

  Entity temperature;
  temperature.id = kTemperature;
  temperature.key = "chip_temperature";
  temperature.name = "Chip temperature";
  temperature.unit = "°C";
  temperature.device_class = "temperature";
  temperature.state_class = "measurement";

  Entity button;
  button.id = kButton;
  button.kind = EntityKind::Event;
  button.key = "boot_button";
  button.name = "BOOT button";
  button.device_class = "button";
  button.options = {"press"};

  Description description;
  description.name = "espnow2mqtt test device";
  description.model = "ESP32-C3";
  description.sw_version = kLibraryVersion;
  description.expire_after_s = 60;
  description.entities = {uptime, temperature, button};
  return description;
}

// Raises the saved boot count. The nonces repeat if two boots share an epoch,
// so nothing may be sent unless this worked.
uint32_t raise_epoch() {
  Preferences flash;
  if (!flash.begin("test-device")) halt("can't open the flash storage");
  const uint32_t last = flash.getUInt("epoch", 0);
  if (last == 0 && flash.isKey("epoch")) halt("can't read the epoch");
  if (flash.putUInt("epoch", last + 1) == 0) halt("can't save the epoch");
  return last + 1;
}

void add_peer(const Mac& address) {
  if (esp_now_is_peer_exist(address.data())) return;
  esp_now_peer_info_t peer = {};  // channel 0 is the current one
  peer.ifidx = WIFI_IF_STA;
  std::copy(address.begin(), address.end(), peer.peer_addr);
  must(esp_now_add_peer(&peer), "esp_now_add_peer");
}

void remember_bridge(uint8_t channel, const Mac& address) {
  if (bridge && bridge->channel == channel && bridge->address == address) return;
  Serial.printf("  bridge is %s on channel %u\n", mac_text(address).c_str(), channel);
  if (bridge && bridge->address != address) esp_now_del_peer(bridge->address.data());
  add_peer(address);
  bridge = BridgeLink{channel, address};
}

std::optional<Ack> wait_for_ack(uint8_t channel, uint32_t counter) {
  const uint32_t start = millis();
  RadioFrame frame;
  for (uint32_t waited = 0; waited < kAckTimeoutMs; waited = millis() - start) {
    if (!xQueueReceive(radio_frames, &frame, pdMS_TO_TICKS(kAckTimeoutMs - waited))) break;
    const ByteView bytes(frame.data, frame.size);
    Result<Header> header = peek_header(bytes);
    if (!header || header->type != PacketType::Ack) continue;

    Result<Packet> packet = open(kKey, bytes);
    if (!packet) {
      Serial.printf("  ignored an Ack: %s\n", error_name(packet.error()));
      continue;
    }
    if (!bridge_seq.accept(packet->header.seq)) {
      Serial.println("  ignored an Ack: Replayed");
      continue;
    }
    Result<Ack> ack = decode_ack(packet->payload);
    if (!ack || ack->in_reply_to != counter) continue;  // the second Ack of an earlier packet
    remember_bridge(channel, frame.source);
    return *ack;
  }
  return std::nullopt;
}

std::optional<Ack> try_channel(uint8_t channel, const Mac& address, int tries, const Bytes& frame,
                               uint32_t counter) {
  esp_err_t err = esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
  if (err != ESP_OK) {
    Serial.printf("  channel %u: %s\n", channel, esp_err_to_name(err));
    return std::nullopt;
  }
  for (int i = 0; i < tries; ++i) {
    err = esp_now_send(address.data(), frame.data(), frame.size());
    if (err != ESP_OK) Serial.printf("  esp_now_send: %s\n", esp_err_to_name(err));
    if (std::optional<Ack> ack = wait_for_ack(channel, counter)) return ack;
  }
  return std::nullopt;
}

// Sends one packet until the bridge confirms it. Every try sends the same
// bytes: if only the Ack got lost, the bridge knows the packet and only repeats
// the Ack.
Ack deliver(PacketType type, const char* name, const Bytes& payload) {
  const Seq seq = must(own_seq->next(), "counter");
  const Bytes frame = must(seal(kKey, Header{type, own_mac, seq, desc_hash, kTtl}, payload), "seal");
  Serial.printf("%s %lu.%lu, %u bytes\n", name, static_cast<unsigned long>(seq.epoch),
                static_cast<unsigned long>(seq.counter), static_cast<unsigned>(frame.size()));
  const uint32_t start = millis();
  for (;;) {
    std::optional<Ack> ack;
    if (bridge) {
      ack = try_channel(bridge->channel, bridge->address, kTriesOnKnownChannel, frame, seq.counter);
      if (!ack) Serial.printf("  no Ack on channel %u\n", bridge->channel);
    }
    if (!ack) Serial.println("  scanning channels 1 to 13");
    for (size_t i = 0; !ack && i < std::size(kChannels); ++i) {
      ack = try_channel(kChannels[i], kBroadcast, kTriesPerScannedChannel, frame, seq.counter);
    }
    if (ack) {
      Serial.printf("  Ack after %lu ms%s\n", static_cast<unsigned long>(millis() - start),
                    ack->describe_again ? ", describe again" : "");
      return *ack;
    }
    Serial.printf("  no Ack on any channel, trying again in %lu s\n",
                  static_cast<unsigned long>(kScanPauseMs / 1000));
    delay(kScanPauseMs);
  }
}

void deliver_report(const Report& report) {
  const Bytes payload = must(encode(report), "report");
  while (deliver(PacketType::Report, "Report", payload).describe_again) {
    for (const Bytes& part : describe_payloads) deliver(PacketType::Describe, "Describe", part);
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(2000);  // time to open a USB serial monitor
  Serial.println("\nespnow2mqtt test device");
  if (kKey.bytes == Key{}.bytes) halt("set the key in include/secrets.h");

  const uint32_t epoch = raise_epoch();
  own_seq.emplace(Seq{epoch, 0});

  const Bytes encoded = must(encode(describe_device()), "description");
  desc_hash = description_hash(encoded);
  describe_payloads = must(split_description(encoded), "description");

  radio_frames = xQueueCreate(8, sizeof(RadioFrame));
  if (!radio_frames) halt("no memory for the radio queue");

  WiFi.setSleep(false);
  if (!WiFi.mode(WIFI_STA)) halt("can't start Wi-Fi");
  // The default country allows channels 1 to 11 only.
  wifi_country_t country = {};
  country.cc[0] = '0';
  country.cc[1] = '1';
  country.schan = 1;
  country.nchan = 13;
  country.policy = WIFI_COUNTRY_POLICY_MANUAL;
  must(esp_wifi_set_country(&country), "esp_wifi_set_country");
  must(esp_wifi_get_mac(WIFI_IF_STA, own_mac.data()), "esp_wifi_get_mac");
  must(esp_now_init(), "esp_now_init");
  must(esp_now_register_recv_cb(on_radio_frame), "esp_now_register_recv_cb");
  add_peer(kBroadcast);

  pinMode(kBootButton, INPUT_PULLUP);
  esp_timer_create_args_t timer_args = {};
  timer_args.callback = poll_button;
  timer_args.name = "button";
  esp_timer_handle_t timer;
  must(esp_timer_create(&timer_args, &timer), "esp_timer_create");
  must(esp_timer_start_periodic(timer, kButtonPollUs), "esp_timer_start_periodic");

  Serial.printf("MAC address %s, epoch %lu, description %u bytes in %u part(s)\n",
                WiFi.macAddress().c_str(), static_cast<unsigned long>(epoch),
                static_cast<unsigned>(encoded.size()),
                static_cast<unsigned>(describe_payloads.size()));
}

void loop() {
  static std::optional<uint32_t> last_report;
  const bool pressed = presses > 0;
  if (!pressed && last_report && millis() - *last_report < kReportIntervalMs) {
    delay(10);
    return;
  }
  last_report = millis();

  const auto uptime_s = static_cast<int32_t>(esp_timer_get_time() / 1000000);
  const float temperature = temperatureRead();
  Serial.printf("\nuptime %ld s, chip %.1f C%s\n", static_cast<long>(uptime_s), temperature,
                pressed ? ", button pressed" : "");
  Report report{{{kUptime, uptime_s}, {kTemperature, temperature}}};
  if (pressed) {
    report.items.push_back({kButton, EnumIndex{0}});
    --presses;
  }
  deliver_report(report);
}
