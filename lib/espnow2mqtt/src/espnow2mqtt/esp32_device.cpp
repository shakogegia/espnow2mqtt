#ifdef ESP_PLATFORM
#include <soc/soc_caps.h>
#endif

#if defined(ESP_PLATFORM) && SOC_WIFI_SUPPORTED

#include <bootloader_common.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_attr.h>
#include <esp_event.h>
#include <esp_idf_version.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_now.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <esp_sleep.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <nvs.h>
#include <nvs_flash.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <type_traits>
#include <utility>

#include "espnow2mqtt/esp32_device.h"

// How pins wake the chip from deep sleep. With E2M_WAKE_GPIO, each pin has its own level.
#if SOC_PM_SUPPORT_EXT0_WAKEUP
#define E2M_WAKE_EXT 1  // see ExtWakePlan
#elif SOC_GPIO_SUPPORT_HP_PERIPH_PD_SLEEP_WAKEUP || SOC_GPIO_SUPPORT_DEEPSLEEP_WAKEUP
#define E2M_WAKE_GPIO 1
#else
#define E2M_WAKE_EXT1 1  // the ESP32-S31. Each pin has its own level too.
#endif

#ifdef ARDUINO
// Arduino would keep every new firmware as soon as it starts.
extern "C" bool verifyRollbackLater() { return true; }
#endif

namespace e2m {
namespace {

constexpr char kTag[] = "espnow2mqtt";
constexpr char kNamespace[] = "e2m_device";
constexpr char kState[] = "state";
constexpr UBaseType_t kQueuedFrames = 12;  // a block of a firmware in short ones has 10
constexpr uint32_t kRestartDelayMs = 1000;
constexpr uint64_t kSleepWithoutPinMs = 60000;

// Kept in deep sleep. The bootloader sets it back to zeros at any other start.
// The ESP32-C2 has no such memory, so there it is always lost.
#if CONFIG_SOC_RTC_FAST_MEM_SUPPORTED || CONFIG_SOC_RTC_SLOW_MEM_SUPPORTED
#define E2M_KEPT RTC_DATA_ATTR
constexpr bool kHasRtcMemory = true;
#else
#define E2M_KEPT
constexpr bool kHasRtcMemory = false;
#endif
E2M_KEPT DeviceRtc rtc_state;
E2M_KEPT PinLevels waited_for;
#if E2M_WAKE_EXT
E2M_KEPT uint8_t ext0_gpio;
#endif

static_assert(std::is_trivially_copyable_v<DeviceFlash>);

// Allocated for each frame, because a few of an update are much longer than the others.
struct RadioFrame {
  Mac from;
  int8_t rssi;
  uint16_t size;
  uint8_t data[];
};

#ifdef ESP_NOW_MAX_DATA_LEN_V2
constexpr bool kTakesLongFrames = true;
#else
constexpr bool kTakesLongFrames = false;  // ESP-IDF before 5.4
#endif

// The rate of a single receiver needs ESP-IDF 5.4 too
#if defined(ESP_NOW_MAX_DATA_LEN_V2) && !CONFIG_IDF_TARGET_ESP32C2
#define E2M_LONG_RANGE 1
constexpr bool kHasLongRange = true;
#else
#define E2M_LONG_RANGE 0
constexpr bool kHasLongRange = false;
#endif

// How much to erase at once. A flash needs only about three times as long for it as for 4 KB,
// but nothing else runs in the meantime.
constexpr uint32_t kEraseBlock = 64 * 1024;
constexpr uint32_t kSector = 4096;

StaticQueue_t queue_state;
uint8_t queue_memory[kQueuedFrames * sizeof(RadioFrame*)];
QueueHandle_t radio_frames = nullptr;
bool hears_all_devices = false;  // changes only while the radio is off

// Runs in the Wi-Fi task. Leaves out what other projects send, and other devices unless
// this one is a relay.
void on_radio_frame(const esp_now_recv_info_t* info, const uint8_t* data, int size) {
  if (size <= 0) return;
  const Result<Header> header = peek_header({data, static_cast<size_t>(size)});
  if (!header) return;
  const bool from_bridge = packet_info(header->type).direction == Direction::BridgeToDevice;
  if (!from_bridge && !hears_all_devices) return;
  auto* frame = static_cast<RadioFrame*>(std::malloc(sizeof(RadioFrame) + size));
  if (!frame) return;
  std::copy_n(info->src_addr, frame->from.size(), frame->from.begin());
  frame->rssi = static_cast<int8_t>(info->rx_ctrl->rssi);
  frame->size = static_cast<uint16_t>(size);
  std::copy_n(data, size, frame->data);
  if (!xQueueSend(radio_frames, &frame, 0)) std::free(frame);
}

RadioFrame* next_radio_frame() {
  RadioFrame* frame = nullptr;
  if (radio_frames) xQueueReceive(radio_frames, &frame, 0);
  return frame;
}

bool worked(const char* what, esp_err_t error) {
  if (error == ESP_OK) return true;
  ESP_LOGE(kTag, "%s: %s", what, esp_err_to_name(error));
  return false;
}

class Esp32Port final : public DevicePort {
 public:
  Mac mac() override {
    Mac mac{};
    worked("mac", esp_read_mac(mac.data(), ESP_MAC_WIFI_STA));
    return mac;
  }

  uint64_t now_ms() override { return static_cast<uint64_t>(esp_timer_get_time()) / 1000; }

  WakeReason wake_reason() override {
    if (esp_reset_reason() != ESP_RST_DEEPSLEEP) return WakeReason::Reset;
    return woken_by(ESP_SLEEP_WAKEUP_TIMER) ? WakeReason::Timer : WakeReason::Pin;
  }

  StartReason start_reason() override {
    switch (esp_reset_reason()) {
      case ESP_RST_POWERON:
        return StartReason::Power;
      case ESP_RST_EXT:
        return StartReason::Reset;
      case ESP_RST_SW:
        return StartReason::Restart;
      case ESP_RST_PANIC:
        return StartReason::Crash;
      case ESP_RST_INT_WDT:
      case ESP_RST_TASK_WDT:
      case ESP_RST_WDT:
        return StartReason::Watchdog;
      case ESP_RST_BROWNOUT:
        return StartReason::Brownout;
      case ESP_RST_DEEPSLEEP:
        return StartReason::None;
      default:
        return StartReason::Other;
    }
  }

  PinLevels wake_pins() override {
    if (esp_reset_reason() != ESP_RST_DEEPSLEEP) return {};
#if E2M_WAKE_GPIO
    const uint64_t pins = esp_sleep_get_gpio_wakeup_status();
#else
    uint64_t pins = esp_sleep_get_ext1_wakeup_status();
#if E2M_WAKE_EXT
    if (woken_by(ESP_SLEEP_WAKEUP_EXT0)) pins |= uint64_t{1} << ext0_gpio;
#endif
#endif
    PinLevels woken;
#if CONFIG_SOC_RTC_FAST_MEM_SUPPORTED || CONFIG_SOC_RTC_SLOW_MEM_SUPPORTED
    woken.high = pins & waited_for.high;
    woken.low = pins & waited_for.low;
#else
    // The levels that it waited for are lost, so assume that the pins still have them.
    for (uint8_t gpio = 0; gpio < GPIO_NUM_MAX; ++gpio) {
      if (pins >> gpio & 1) woken.add(gpio, gpio_get_level(static_cast<gpio_num_t>(gpio)));
    }
#endif
    return woken;
  }

  DeviceRtc take_rtc() override { return std::exchange(rtc_state, DeviceRtc{}); }
  void keep_rtc(const DeviceRtc& rtc) override { rtc_state = rtc; }
  bool has_rtc() override { return kHasRtcMemory; }

  std::optional<DeviceFlash> load() override {
    if (!open_flash()) return std::nullopt;
    DeviceFlash flash;
    size_t size = sizeof flash;
    const esp_err_t error = nvs_get_blob(nvs_, kState, &flash, &size);
    // Another size is another library version, so this device has to pair again.
    // But a new firmware on trial must leave the pairing to the old one.
    if (firmware_on_trial() && error == ESP_ERR_NVS_INVALID_LENGTH) return std::nullopt;
    const bool none = error == ESP_ERR_NVS_NOT_FOUND || error == ESP_ERR_NVS_INVALID_LENGTH;
    if (none || (error == ESP_OK && size != sizeof flash)) return DeviceFlash{};
    if (!worked("read flash", error)) return std::nullopt;
    return flash;
  }

  bool save(const DeviceFlash& flash) override {
    return open_flash() && worked("write flash", nvs_set_blob(nvs_, kState, &flash, sizeof flash)) &&
           worked("commit flash", nvs_commit(nvs_));
  }

  bool start_radio(bool hears_devices) override {
    if (!open_flash()) return false;  // the radio keeps its calibration there
    hears_all_devices = hears_devices;
    if (!radio_frames) {
      radio_frames =
          xQueueCreateStatic(kQueuedFrames, sizeof(RadioFrame*), queue_memory, &queue_state);
    }
    while (RadioFrame* old = next_radio_frame()) std::free(old);
    peers_ = {};
    broadcasts_ = {};
    long_range_ = false;

    // The Wi-Fi driver posts events, but it needs no network stack.
    const esp_err_t loop = esp_event_loop_create_default();
    if (loop != ESP_ERR_INVALID_STATE && !worked("event loop", loop)) return false;
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    config.nvs_enable = 0;
    // Without this, channels 12 and 13 are not allowed.
    wifi_country_t country{};
    std::copy_n("01", 3, country.cc);
    country.schan = 1;
    country.nchan = 13;
    country.policy = WIFI_COUNTRY_POLICY_MANUAL;
    return worked("esp_wifi_init", esp_wifi_init(&config)) &&
           worked("esp_wifi_set_storage", esp_wifi_set_storage(WIFI_STORAGE_RAM)) &&
           worked("esp_wifi_set_mode", esp_wifi_set_mode(WIFI_MODE_STA)) &&
           worked("esp_wifi_set_country", esp_wifi_set_country(&country)) &&
           worked("esp_wifi_start", esp_wifi_start()) &&
           worked("esp_wifi_set_ps", esp_wifi_set_ps(WIFI_PS_NONE)) &&
           worked("esp_now_init", esp_now_init()) &&
           worked("esp_now_register_recv_cb", esp_now_register_recv_cb(on_radio_frame)) &&
           add_peer(kBroadcast);
  }

  void stop_radio() override {
    worked("esp_now_deinit", esp_now_deinit());
    worked("esp_wifi_stop", esp_wifi_stop());
    worked("esp_wifi_deinit", esp_wifi_deinit());
  }

  bool has_long_range() override { return kHasLongRange; }
  void use_long_range() override {
#if E2M_LONG_RANGE
#if CONFIG_SOC_WIFI_SUPPORT_5G
    wifi_protocols_t modes{};
    long_range_ = worked("esp_wifi_get_protocols", esp_wifi_get_protocols(WIFI_IF_STA, &modes));
    modes.ghz_2g |= WIFI_PROTOCOL_LR;
    long_range_ = long_range_ &&
                  worked("esp_wifi_set_protocols", esp_wifi_set_protocols(WIFI_IF_STA, &modes));
#else
    uint8_t modes = 0;
    long_range_ = worked("esp_wifi_get_protocol", esp_wifi_get_protocol(WIFI_IF_STA, &modes)) &&
                  worked("esp_wifi_set_protocol",
                         esp_wifi_set_protocol(WIFI_IF_STA, modes | WIFI_PROTOCOL_LR));
#endif
#endif
  }

  void set_channel(uint8_t channel) override {
    worked("esp_wifi_set_channel", esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE));
  }

  // There is no power to set before the radio has started, and a stop forgets it.
  bool can_lower_power() override { return true; }
  void set_low_power(bool low) override {
    constexpr auto low_power = static_cast<int8_t>(kLowPowerDbm * 4);
    if (low && !worked("esp_wifi_get_max_tx_power", esp_wifi_get_max_tx_power(&full_power_))) {
      return;
    }
    worked("esp_wifi_set_max_tx_power",
           esp_wifi_set_max_tx_power(low ? std::min(low_power, full_power_) : full_power_));
  }

  // The session sends again if this fails.
  void send(const Frame& frame) override {
    // Once the radio has that mode, a peer without a rate of its own may get it for everything
    if (frame.to != kBroadcast && !use_peer(frame.to)) return;
    set_rate(frame.to == kBroadcast ? broadcasts_ : peers_[0].air, frame);
    worked("esp_now_send", esp_now_send(frame.to.data(), frame.bytes.data(), frame.bytes.size()));
  }

  std::optional<HeardFrame> receive() override {
    RadioFrame* frame = next_radio_frame();
    if (!frame) return std::nullopt;
    HeardFrame heard{frame->from, Bytes(frame->data, frame->data + frame->size), frame->rssi};
    std::free(frame);
    return heard;
  }
  bool takes_long_frames() override { return kTakesLongFrames; }

  bool can_update() override { return true; }
  std::optional<UpdateProblem> store_firmware(const FirmwarePart& part) override {
    if (part.offset == 0) {
      if (update_ != 0) esp_ota_abort(update_);
      update_ = 0;
      target_ = esp_ota_get_next_update_partition(nullptr);
      if (!target_ || part.size > target_->size) return UpdateProblem::NoRoom;
      // It erases only as much as this says
      const uint32_t first = std::min(part.size, kEraseBlock);
      if (!worked("start update", esp_ota_begin(target_, first, &update_))) {
        return UpdateProblem::FlashFailed;
      }
    }
    if (!erase_for(part)) return UpdateProblem::FlashFailed;
    if (!worked("write update", esp_ota_write(update_, part.data.data(), part.data.size()))) {
      return UpdateProblem::FlashFailed;
    }
    if (!part.last) return std::nullopt;
    const esp_ota_handle_t update = std::exchange(update_, 0);
    // It also refuses the firmware of another chip.
    if (!worked("check update", esp_ota_end(update)) ||
        !worked("choose update", esp_ota_set_boot_partition(target_))) {
      return UpdateProblem::FlashFailed;
    }
    return std::nullopt;
  }

  bool firmware_on_trial() override {
    esp_ota_img_states_t state;
    const bool on_trial =
        esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
        state == ESP_OTA_IMG_PENDING_VERIFY;
#if CONFIG_BOOTLOADER_RESERVE_RTC_MEM
    // After a deep sleep, the bootloader would start this one again instead of the old one
    if (on_trial) bootloader_common_reset_rtc_retain_mem();
#endif
    return on_trial;
  }

  void keep_firmware() override {
    worked("keep firmware", esp_ota_mark_app_valid_cancel_rollback());
  }

  void deep_sleep(const Sleep& sleep) override {
    uint64_t ms = sleep.ms;
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    if (!wake_on(sleep.pins) && ms == 0) ms = kSleepWithoutPinMs;
    if (ms > 0) worked("wake timer", esp_sleep_enable_timer_wakeup(ms * 1000));
    esp_deep_sleep_start();
  }

  void restart() override {
    vTaskDelay(pdMS_TO_TICKS(kRestartDelayMs));  // or a broken flash restarts it all the time
    esp_restart();
  }

  void log(const char* text) override { ESP_LOGW(kTag, "%s", text); }

 private:
  // The blocks in which the part ends. store_firmware() has erased the first one.
  bool erase_for(const FirmwarePart& part) {
    const uint32_t end = part.offset + part.data.size();
    const uint32_t block = (end - 1) / kEraseBlock * kEraseBlock;
    if (block == 0 || block < part.offset) return true;
    const uint32_t size =
        (std::min(part.size - block, kEraseBlock) + kSector - 1) / kSector * kSector;
    return worked("erase flash", esp_partition_erase_range(target_, block, size));
  }

  bool open_flash() {
    if (nvs_ != 0) return true;
    esp_err_t error = nvs_flash_init();
    if (error == ESP_ERR_NVS_NO_FREE_PAGES || error == ESP_ERR_NVS_NEW_VERSION_FOUND) {
      if (firmware_on_trial()) return worked("open flash", error);
      // The key and the epoch go together, so no nonce can repeat.
      if (!worked("erase flash", nvs_flash_erase())) return false;
      error = nvs_flash_init();
    }
    return worked("open flash", error) &&
           worked("open flash", nvs_open(kNamespace, NVS_READWRITE, &nvs_));
  }

  // Frames to one can still wait when a relay sends the first one to the other.
  bool use_peer(const Mac& mac) {
    if (peers_[0].mac != mac) std::swap(peers_[0], peers_[1]);  // the one used last is the first
    Peer& peer = peers_[0];
    if (peer.mac != mac) {
      if (peer.mac) worked("esp_now_del_peer", esp_now_del_peer(peer.mac->data()));
      peer = {};
      if (!add_peer(mac)) return false;
      peer.mac = mac;
    }
    return true;
  }

  // How frames to one address go out
  struct Air {
    Rate rate = Rate::Mbit1;
    bool long_range = false;
    bool is_set = false;  // or the driver chooses it
  };

  // Without it, the frames only take longer.
  void set_rate(Air& air, const Frame& frame) const {
    const bool far = frame.long_range && long_range_;
    const bool same = air.rate == frame.rate && air.long_range == far;
    if (same && (air.is_set || !long_range_)) return;
    air = {frame.rate, far, true};
#ifdef ESP_NOW_MAX_DATA_LEN_V2
    // All of 802.11b
    constexpr wifi_phy_rate_t kPhyRates[kRates] = {WIFI_PHY_RATE_1M_L, WIFI_PHY_RATE_5M_L,
                                                   WIFI_PHY_RATE_11M_L};
    esp_now_rate_config_t config{};
    config.phymode = far ? WIFI_PHY_MODE_LR : WIFI_PHY_MODE_11B;
    config.rate = far ? WIFI_PHY_RATE_LORA_250K : kPhyRates[static_cast<size_t>(frame.rate)];
    worked("esp_now_set_peer_rate_config", esp_now_set_peer_rate_config(frame.to.data(), &config));
#endif
  }

  static bool add_peer(const Mac& mac) {
    esp_now_peer_info_t peer{};
    std::copy(mac.begin(), mac.end(), peer.peer_addr);
    peer.ifidx = WIFI_IF_STA;
    return worked("esp_now_add_peer", esp_now_add_peer(&peer));
  }

  static bool woken_by(esp_sleep_source_t source) {
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
    return esp_sleep_get_wakeup_causes() & BIT(source);
#else
    return esp_sleep_get_wakeup_cause() == source;
#endif
  }

  // False if a pin can't wake the chip.
  static bool wake_on(const std::vector<WakePin>& pins) {
    bool all = true;
    std::vector<WakePin> usable;
    for (const WakePin& pin : pins) {
      if (set_up(pin)) {
        usable.push_back(pin);
      } else {
        all = false;
      }
    }
    waited_for = {};
    if (usable.empty()) return all;
    vTaskDelay(1);  // for the pulls to charge the wires

    // The chip can only wake on a level, so wake on the one that would be news.
    for (const WakePin& pin : usable) {
      const auto gpio = static_cast<gpio_num_t>(pin.gpio);
      waited_for.add(pin.gpio, !pin.reported.value_or(gpio_get_level(gpio)));
    }
    return wait_for(usable) && all;
  }

  static bool set_up(const WakePin& pin) {
    if (!esp_sleep_is_valid_wakeup_gpio(static_cast<gpio_num_t>(pin.gpio))) {
      ESP_LOGE(kTag, "GPIO %u can't wake this chip", pin.gpio);
      return false;
    }
    gpio_config_t input{};
    input.pin_bit_mask = uint64_t{1} << pin.gpio;
    input.mode = GPIO_MODE_INPUT;
    input.pull_up_en = pin.pull == Pull::Up ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
    input.pull_down_en = pin.pull == Pull::Down ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE;
    return worked("wake pin", gpio_config(&input));
  }

#if E2M_WAKE_GPIO
  static bool wait_for(const std::vector<WakePin>& pins) {
    bool all = true;
    for (const WakePin& pin : pins) {
      const uint64_t mask = uint64_t{1} << pin.gpio;
      const bool level = waited_for.has(pin.gpio, true);
      // ESP-IDF would now pull the pin away from the level it waits for, against
      // the pull that a contact needs. The hold keeps ours, and ends at the wake.
      all &= worked("wake pin", gpio_hold_en(static_cast<gpio_num_t>(pin.gpio))) &&
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
             worked("wake pin", esp_sleep_enable_gpio_wakeup_on_hp_periph_powerdown(
                                    mask, static_cast<esp_sleep_gpio_wake_up_mode_t>(level)));
#else
             worked("wake pin", esp_deep_sleep_enable_gpio_wakeup(
                                    mask, static_cast<esp_deepsleep_gpio_wake_up_mode_t>(level)));
#endif
    }
    return all;
  }
#else
  static bool wait_for(const std::vector<WakePin>& pins) {
    bool all = true;
#if E2M_WAKE_EXT
#if CONFIG_IDF_TARGET_ESP32
    constexpr bool kAnyLow = false;
    constexpr auto kLow = ESP_EXT1_WAKEUP_ALL_LOW;
#else
    constexpr bool kAnyLow = true;
    constexpr auto kLow = ESP_EXT1_WAKEUP_ANY_LOW;
#endif
    const ExtWakePlan plan = plan_ext_wake(waited_for, kAnyLow);
    if (plan.ext0) {
      ext0_gpio = *plan.ext0;
      all &= worked("wake pin", esp_sleep_enable_ext0_wakeup(static_cast<gpio_num_t>(ext0_gpio),
                                                             plan.ext0_level));
    }
    if (plan.ext1) {
      all &= worked("wake pins", esp_sleep_enable_ext1_wakeup_io(
                                     plan.ext1, plan.ext1_level ? ESP_EXT1_WAKEUP_ANY_HIGH : kLow));
    }
    for (const WakePin& pin : pins) {
      if (!(plan.left_out >> pin.gpio & 1)) continue;
      ESP_LOGW(kTag, "GPIO %u can't wake the chip now, because of the levels of the other pins",
               pin.gpio);
      all = false;
    }
#else
    if (waited_for.high) {
      all &= worked("wake pins",
                    esp_sleep_enable_ext1_wakeup_io(waited_for.high, ESP_EXT1_WAKEUP_ANY_HIGH));
    }
    if (waited_for.low) {
      all &= worked("wake pins",
                    esp_sleep_enable_ext1_wakeup_io(waited_for.low, ESP_EXT1_WAKEUP_ANY_LOW));
    }
#endif
    // The pulls of the pins need this part of the chip.
    all &= worked("wake pins", esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON));
    for (const WakePin& wake : pins) {
      const auto pin = static_cast<gpio_num_t>(wake.gpio);
      all &= worked("wake pin",
                    (wake.pull == Pull::Up ? rtc_gpio_pullup_en : rtc_gpio_pullup_dis)(pin)) &&
             worked("wake pin",
                    (wake.pull == Pull::Down ? rtc_gpio_pulldown_en : rtc_gpio_pulldown_dis)(pin));
    }
    return all;
  }
#endif

  nvs_handle_t nvs_ = 0;
  esp_ota_handle_t update_ = 0;
  const esp_partition_t* target_ = nullptr;
  struct Peer {
    std::optional<Mac> mac;
    Air air;
  };
  std::array<Peer, 2> peers_;
  Air broadcasts_;
  bool long_range_ = false;
  int8_t full_power_ = 0;  // in quarters of a dBm, from the last switch to low power
};

}  // namespace

DevicePort& esp32_port() {
  static Esp32Port port;
  return port;
}

}  // namespace e2m

#endif
