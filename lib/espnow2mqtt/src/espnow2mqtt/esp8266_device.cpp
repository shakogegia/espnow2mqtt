#ifdef ESP8266

#include "espnow2mqtt/esp8266_device.h"

#include <Arduino.h>
#include <bearssl/bearssl.h>
#include <eboot_command.h>
#include <espnow.h>
#include <esp8266_peri.h>
#include <flash_hal.h>
#include <user_interface.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <optional>

#include "espnow2mqtt/esp8266_update.h"
#include "espnow2mqtt/flash_log.h"
#include "espnow2mqtt/random.h"

namespace e2m {
namespace {

constexpr size_t kQueuedFrames = 8;
constexpr uint32_t kRestartDelayMs = 1000;
constexpr uint64_t kSleepWithoutPinMs = 60000;
constexpr uint32_t kRadioStartMs = 1000;
constexpr uint32_t kFlashAddress = 0x40200000;
// The chip keeps how it was started. A restart then waits for the computer again.
constexpr uint32_t kUartBoot = 1;

// The core uses the first 128 of the 512 bytes for updates over the air.
constexpr size_t kRtcUserMemory = 512;
constexpr size_t kRtcOffset = (kRtcUserMemory - sizeof(DeviceRtc)) / 4;  // in words
static_assert(sizeof(DeviceRtc) % 4 == 0);
using RtcWords = std::array<uint32_t, sizeof(DeviceRtc) / 4>;

struct RadioFrame {
  Mac from;
  uint8_t size;
  uint8_t data[kMaxFrame];
};

// The SDK calls on_radio_frame() only while the sketch waits or its loop() has
// returned, so nothing here needs a lock.
RadioFrame radio_frames[kQueuedFrames];
size_t first_frame = 0;
size_t waiting_frames = 0;
bool hears_all_devices = false;

// Leaves out what other projects send, and other devices unless this one is a relay.
void on_radio_frame(uint8_t* from, uint8_t* data, uint8_t size) {
  if (size > kMaxFrame || waiting_frames == kQueuedFrames) return;
  const Result<Header> header = peek_header({data, size});
  if (!header) return;
  const bool from_bridge = packet_info(header->type).direction == Direction::BridgeToDevice;
  if (!from_bridge && !hears_all_devices) return;
  RadioFrame& frame = radio_frames[(first_frame + waiting_frames) % kQueuedFrames];
  std::copy_n(from, frame.from.size(), frame.from.begin());
  frame.size = size;
  std::copy_n(data, size, frame.data);
  ++waiting_frames;
}

bool worked(const char* what, bool ok) {
  if (!ok) os_printf("espnow2mqtt: %s failed\n", what);
  return ok;
}

bool add_broadcast_peer() {
  Mac to = kBroadcast;
  return worked("esp_now_add_peer",
                esp_now_add_peer(to.data(), ESP_NOW_ROLE_COMBO, 0, nullptr, 0) == 0);
}

class Sector final : public FlashSector {
 public:
  explicit Sector(uint32_t start) : start_(start) {}

  bool read(size_t offset, uint32_t* data, size_t size) override {
    return worked("read flash", ESP.flashRead(start_ + offset, data, size));
  }
  bool write(size_t offset, const uint32_t* data, size_t size) override {
    return worked("write flash", ESP.flashWrite(start_ + offset, data, size));
  }
  bool erase() override { return worked("erase flash", ESP.flashEraseSector(start_ / kSize)); }

 private:
  const uint32_t start_;  // from the start of the flash
};

// Where the pairing is, in two copies, so that a power loss during an erase can't lose it.
//
// The linker scripts reserve one sector, for the EEPROM library. The other copy takes the
// last sector of the flash that a firmware and its update share, in front of the file
// system. Without the EEPROM sector, both copies are there. An update of ours ends in
// front of them. An older version's doesn't, and neither does the core's: what those leave
// there is no value, and the next save erases it.
struct Storage {
  explicit Storage(bool has_eeprom_sector) {
    const uint32_t free_end = FS_start - kFlashAddress;
    const uint32_t taken = (has_eeprom_sector ? 1 : 2) * FlashSector::kSize;
    // Not if the firmware itself reaches that far
    const bool fits = free_end >= taken && ESP.getSketchSize() <= free_end - taken;
    update_end = fits ? free_end - taken : free_end;
    if (has_eeprom_sector) {
      first.emplace(EEPROM_start - kFlashAddress);
      if (fits) second.emplace(update_end);
    } else if (fits) {
      first.emplace(update_end + FlashSector::kSize);
      second.emplace(update_end);
    }
    if (first) log.emplace(*first, second ? &*second : nullptr);
  }

  uint32_t update_end;  // of the flash that a new firmware can wait in
  std::optional<Sector> first;
  std::optional<Sector> second;
  std::optional<FlashLog<DeviceFlash>> log;
};

// There is one port on a chip.
Storage& storage(bool has_eeprom_sector) {
  static Storage storage(has_eeprom_sector);
  return storage;
}

class WholeFlash final : public Esp8266Flash {
 public:
  bool read(uint32_t at, uint8_t* out, size_t size) override {
    ESP.wdtFeed();
    return worked("read flash", ESP.flashRead(at, out, size));
  }
  bool write(uint32_t at, const uint8_t* data, size_t size) override {
    return worked("write flash", ESP.flashWrite(at, data, size));
  }
  bool erase(uint32_t sector) override {
    ESP.wdtFeed();
    return worked("erase flash", ESP.flashEraseSector(sector));
  }
};

}  // namespace

// Espressif doesn't say how good the chip's random numbers are, only that they
// need the radio, which is on while a device pairs. So this takes 16 times as
// many as it needs, some time apart, and hashes them.
bool fill_random(uint8_t* out, size_t size) {
  uint8_t digest[br_sha256_SIZE];
  if (size > sizeof digest || wifi_get_opmode() == NULL_MODE) return false;
  br_sha256_context hash;
  br_sha256_init(&hash);
  for (size_t i = 0; i < 128; ++i) {
    const uint32_t sample[] = {ESP.random(), ESP.getCycleCount()};
    br_sha256_update(&hash, sample, sizeof sample);
    delayMicroseconds(20);
  }
  br_sha256_out(&hash, digest);
  std::copy_n(digest, size, out);
  return true;
}

Mac Esp8266Port::mac() {
  Mac mac{};
  worked("mac", wifi_get_macaddr(STATION_IF, mac.data()));
  return mac;
}

uint64_t Esp8266Port::now_ms() { return micros64() / 1000; }

WakeReason Esp8266Port::wake_reason() {
  const bool woke = ESP.getResetInfoPtr()->reason == REASON_DEEP_SLEEP_AWAKE;
  return woke ? WakeReason::Timer : WakeReason::Reset;
}

StartReason Esp8266Port::start_reason() {
  switch (ESP.getResetInfoPtr()->reason) {
    case REASON_DEFAULT_RST:
      return StartReason::Power;
    case REASON_EXT_SYS_RST:
      return StartReason::Reset;
    case REASON_SOFT_RESTART:
      return StartReason::Restart;
    case REASON_EXCEPTION_RST:
      return StartReason::Crash;
    case REASON_WDT_RST:
    case REASON_SOFT_WDT_RST:
      return StartReason::Watchdog;
    case REASON_DEEP_SLEEP_AWAKE:
      return StartReason::None;
    default:
      return StartReason::Other;
  }
}

DeviceRtc Esp8266Port::take_rtc() {
  RtcWords words{};
  ESP.rtcUserMemoryRead(kRtcOffset, words.data(), sizeof words);
  DeviceRtc rtc;
  std::memcpy(static_cast<void*>(&rtc), words.data(), sizeof rtc);
  words.fill(0);
  // The same counter must not come back after a crash.
  if (!ESP.rtcUserMemoryWrite(kRtcOffset, words.data(), sizeof words)) return DeviceRtc{};
  return rtc;
}

void Esp8266Port::keep_rtc(const DeviceRtc& rtc) {
  RtcWords words;
  std::memcpy(words.data(), &rtc, sizeof rtc);
  worked("write RTC memory", ESP.rtcUserMemoryWrite(kRtcOffset, words.data(), sizeof words));
}

std::optional<DeviceFlash> Esp8266Port::load() {
  Storage& flash = storage(has_eeprom_sector_);
  return flash.log ? flash.log->load() : std::nullopt;
}

bool Esp8266Port::save(const DeviceFlash& flash) {
  Storage& to = storage(has_eeprom_sector_);
  return to.log && to.log->save(flash);
}

bool Esp8266Port::has_flash() { return storage(has_eeprom_sector_).log.has_value(); }

bool Esp8266Port::found_saved() {
  Storage& flash = storage(has_eeprom_sector_);
  return flash.log && flash.log->has_value();
}

bool Esp8266Port::start_radio(bool hears_devices) {
  hears_all_devices = hears_devices;
  waiting_frames = 0;

  // The core puts the radio to sleep at the start.
  if (wifi_fpm_get_sleep_type() != NONE_SLEEP_T) {
    wifi_fpm_do_wakeup();
    wifi_fpm_close();
  }
  if (!worked("wifi_set_opmode", wifi_set_opmode_current(STATION_MODE))) return false;
  for (uint32_t ms = 0; wifi_get_opmode() != STATION_MODE && ms < kRadioStartMs; ms += 10) {
    delay(10);
  }
  // The chip may remember a network of an earlier sketch, and joining it would
  // change the channel.
  wifi_station_set_reconnect_policy(false);
  wifi_station_disconnect();
  wifi_country_t country{};
  std::copy_n("01", 3, country.cc);
  country.schan = 1;
  country.nchan = 13;
  country.policy = WIFI_COUNTRY_POLICY_MANUAL;
  return worked("wifi mode", wifi_get_opmode() == STATION_MODE) &&
         worked("wifi_set_country", wifi_set_country(&country)) &&
         worked("wifi_set_sleep_type", wifi_set_sleep_type(NONE_SLEEP_T)) &&
         worked("esp_now_init", esp_now_init() == 0) &&
         worked("esp_now_set_self_role", esp_now_set_self_role(ESP_NOW_ROLE_COMBO) == 0) &&
         worked("esp_now_register_recv_cb", esp_now_register_recv_cb(on_radio_frame) == 0) &&
         add_broadcast_peer();
}

void Esp8266Port::stop_radio() {
  worked("esp_now_deinit", esp_now_deinit() == 0);
  worked("wifi_set_opmode", wifi_set_opmode_current(NULL_MODE));
}

void Esp8266Port::set_channel(uint8_t channel) {
  worked("wifi_set_channel", wifi_set_channel(channel));
}

// Always a broadcast. Into a frame to one address, the SDK writes that address as
// the BSSID too, where an ESP32 writes the broadcast address. An ESP32 that has
// joined a router never gets such a frame, and the bridge is one.
// The session sends again if this fails.
void Esp8266Port::send(const Frame& frame) {
  // The SDK's functions lack const, but don't change what they send.
  Mac to = kBroadcast;
  uint8_t* data = const_cast<uint8_t*>(frame.bytes.data());
  worked("esp_now_send", esp_now_send(to.data(), data, frame.bytes.size()) == 0);
}

std::optional<HeardFrame> Esp8266Port::receive() {
  if (waiting_frames == 0) return std::nullopt;
  const RadioFrame& frame = radio_frames[first_frame];
  HeardFrame heard{frame.from, Bytes(frame.data, frame.data + frame.size)};
  first_frame = (first_frame + 1) % kQueuedFrames;
  --waiting_frames;
  return heard;
}

void Esp8266Port::deep_sleep(const Sleep& sleep) {
  uint64_t ms = sleep.ms;
  for (const WakePin& pin : sleep.pins) {
    os_printf("espnow2mqtt: only RST can wake an ESP8266, not GPIO%u\n", pin.gpio);
    if (ms == 0) ms = kSleepWithoutPinMs;
  }
  // Beyond its limit, the timer never fires. 0 is no timer at all.
  ESP.deepSleep(std::min(ms * 1000, ESP.deepSleepMax()));
}

std::optional<UpdateProblem> Esp8266Port::store_firmware(const FirmwarePart& part) {
  if (part.offset == 0) {
    eboot_command_clear();  // or a crash from now on would start half a firmware
    if ((GPI >> 16 & 0xf) == kUartBoot) return UpdateProblem::NeedsReset;
    if (!worked("size of the flash", ESP.checkFlashConfig())) return UpdateProblem::FlashFailed;
  }
  static WholeFlash flash;
  static Esp8266Update update(flash);
  const uint32_t room_end = storage(has_eeprom_sector_).update_end;
  if (const auto problem = update.store(part, ESP.getSketchSize(), room_end)) return problem;
  if (!part.last) return std::nullopt;
  eboot_command order{};
  order.action = ACTION_COPY_RAW;
  order.args[0] = update.start();
  order.args[1] = 0;
  order.args[2] = part.size;
  eboot_command_write(&order);
  return std::nullopt;
}

void Esp8266Port::restart() {
  delay(kRestartDelayMs);  // or a broken flash restarts it all the time
  ESP.restart();
}

void Esp8266Port::log(const char* text) { os_printf("espnow2mqtt: %s\n", text); }

Esp8266Port& esp8266_port() {
  static Esp8266Port port;
  return port;
}

}  // namespace e2m

#endif
