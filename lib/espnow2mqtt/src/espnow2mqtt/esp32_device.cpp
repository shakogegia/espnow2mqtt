#ifdef ESP_PLATFORM
#include <soc/soc_caps.h>
#endif

#if defined(ESP_PLATFORM) && SOC_WIFI_SUPPORTED

#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_attr.h>
#include <esp_event.h>
#include <esp_idf_version.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_now.h>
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
#include <type_traits>
#include <utility>

#include "espnow2mqtt/esp32_device.h"

// How a pin wakes the chip from deep sleep. The S31 has only EXT1.
#if SOC_PM_SUPPORT_EXT0_WAKEUP
#define E2M_WAKE_ON_EXT0 1
#elif !SOC_GPIO_SUPPORT_HP_PERIPH_PD_SLEEP_WAKEUP && !SOC_GPIO_SUPPORT_DEEPSLEEP_WAKEUP
#define E2M_WAKE_ON_EXT1 1
#endif

namespace e2m {
namespace {

constexpr char kTag[] = "espnow2mqtt";
constexpr char kNamespace[] = "e2m_device";
constexpr char kState[] = "state";
constexpr UBaseType_t kQueuedFrames = 8;
constexpr uint32_t kRestartDelayMs = 1000;
constexpr uint64_t kSleepWithoutPinMs = 60000;

// The bootloader sets it back to zeros at any start that is not a wake.
#if CONFIG_SOC_RTC_FAST_MEM_SUPPORTED || CONFIG_SOC_RTC_SLOW_MEM_SUPPORTED
RTC_DATA_ATTR
#endif
DeviceRtc rtc_state;

static_assert(std::is_trivially_copyable_v<DeviceFlash>);

struct RadioFrame {
  uint8_t size;
  uint8_t data[kMaxFrame];
};

StaticQueue_t queue_state;
uint8_t queue_memory[kQueuedFrames * sizeof(RadioFrame)];
QueueHandle_t radio_frames = nullptr;

// Runs in the Wi-Fi task. Leaves out what other devices and other projects send.
void on_radio_frame(const esp_now_recv_info_t*, const uint8_t* data, int size) {
  if (size <= 0 || static_cast<size_t>(size) > kMaxFrame) return;
  const Result<Header> header = peek_header({data, static_cast<size_t>(size)});
  if (!header || packet_info(header->type).direction != Direction::BridgeToDevice) return;
  RadioFrame frame;
  frame.size = static_cast<uint8_t>(size);
  std::copy_n(data, size, frame.data);
  xQueueSend(radio_frames, &frame, 0);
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
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
    const bool timer = esp_sleep_get_wakeup_causes() & BIT(ESP_SLEEP_WAKEUP_TIMER);
#else
    const bool timer = esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER;
#endif
    return timer ? WakeReason::Timer : WakeReason::Pin;
  }

  DeviceRtc take_rtc() override { return std::exchange(rtc_state, DeviceRtc{}); }
  void keep_rtc(const DeviceRtc& rtc) override { rtc_state = rtc; }

  std::optional<DeviceFlash> load() override {
    if (!open_flash()) return std::nullopt;
    DeviceFlash flash;
    size_t size = sizeof flash;
    const esp_err_t error = nvs_get_blob(nvs_, kState, &flash, &size);
    // Another size is another library version, so this device has to pair again.
    const bool none = error == ESP_ERR_NVS_NOT_FOUND || error == ESP_ERR_NVS_INVALID_LENGTH;
    if (none || (error == ESP_OK && size != sizeof flash)) return DeviceFlash{};
    if (!worked("read flash", error)) return std::nullopt;
    return flash;
  }

  bool save(const DeviceFlash& flash) override {
    return open_flash() && worked("write flash", nvs_set_blob(nvs_, kState, &flash, sizeof flash)) &&
           worked("commit flash", nvs_commit(nvs_));
  }

  bool start_radio() override {
    if (!open_flash()) return false;  // the radio keeps its calibration there
    if (!radio_frames) {
      radio_frames =
          xQueueCreateStatic(kQueuedFrames, sizeof(RadioFrame), queue_memory, &queue_state);
    }
    xQueueReset(radio_frames);
    peer_.reset();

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

  void set_channel(uint8_t channel) override {
    worked("esp_wifi_set_channel", esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE));
  }

  // The session sends again if this fails.
  void send(const Frame& frame) override {
    if (frame.to != kBroadcast && frame.to != peer_) {
      if (peer_) worked("esp_now_del_peer", esp_now_del_peer(peer_->data()));
      peer_.reset();
      if (!add_peer(frame.to)) return;
      peer_ = frame.to;
    }
    worked("esp_now_send", esp_now_send(frame.to.data(), frame.bytes.data(), frame.bytes.size()));
  }

  std::optional<Bytes> receive() override {
    RadioFrame frame;
    if (!radio_frames || !xQueueReceive(radio_frames, &frame, 0)) return std::nullopt;
    return Bytes(frame.data, frame.data + frame.size);
  }

  void deep_sleep(const Sleep& sleep) override {
    uint64_t ms = sleep.ms;
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    if (sleep.pin && !wake_on(*sleep.pin) && ms == 0) ms = kSleepWithoutPinMs;
    if (ms > 0) worked("wake timer", esp_sleep_enable_timer_wakeup(ms * 1000));
    esp_deep_sleep_start();
  }

  void restart() override {
    vTaskDelay(pdMS_TO_TICKS(kRestartDelayMs));  // or a broken flash restarts it all the time
    esp_restart();
  }

  void log(const char* text) override { ESP_LOGW(kTag, "%s", text); }

 private:
  bool open_flash() {
    if (nvs_ != 0) return true;
    esp_err_t error = nvs_flash_init();
    if (error == ESP_ERR_NVS_NO_FREE_PAGES || error == ESP_ERR_NVS_NEW_VERSION_FOUND) {
      // The key and the epoch go together, so no nonce can repeat.
      if (!worked("erase flash", nvs_flash_erase())) return false;
      error = nvs_flash_init();
    }
    return worked("open flash", error) &&
           worked("open flash", nvs_open(kNamespace, NVS_READWRITE, &nvs_));
  }

  static bool add_peer(const Mac& mac) {
    esp_now_peer_info_t peer{};
    std::copy(mac.begin(), mac.end(), peer.peer_addr);
    peer.ifidx = WIFI_IF_STA;
    return worked("esp_now_add_peer", esp_now_add_peer(&peer));
  }

  // The chip can only wake on a level, so wake on the one that would be news.
  static bool wake_on(const WakePin& wake) {
    const gpio_num_t pin = static_cast<gpio_num_t>(wake.gpio);
    gpio_config_t input{};
    input.pin_bit_mask = uint64_t{1} << wake.gpio;
    input.mode = GPIO_MODE_INPUT;
    input.pull_up_en = wake.pull == Pull::Up ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
    input.pull_down_en = wake.pull == Pull::Down ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE;
    if (!esp_sleep_is_valid_wakeup_gpio(pin)) {
      ESP_LOGE(kTag, "GPIO %u can't wake this chip", wake.gpio);
      return false;
    }
    if (!worked("wake pin", gpio_config(&input))) return false;
    vTaskDelay(1);  // for the pull to charge the wire
    const int next = !wake.reported.value_or(gpio_get_level(pin));
#if E2M_WAKE_ON_EXT0 || E2M_WAKE_ON_EXT1
#if E2M_WAKE_ON_EXT0
    const esp_err_t enabled = esp_sleep_enable_ext0_wakeup(pin, next);
#else
    const esp_err_t enabled = esp_sleep_enable_ext1_wakeup_io(
        input.pin_bit_mask, next ? ESP_EXT1_WAKEUP_ANY_HIGH : ESP_EXT1_WAKEUP_ANY_LOW);
#endif
    return worked("wake pin", enabled) &&
           worked("wake pin", (wake.pull == Pull::Up ? rtc_gpio_pullup_en : rtc_gpio_pullup_dis)(pin)) &&
           worked("wake pin",
                  (wake.pull == Pull::Down ? rtc_gpio_pulldown_en : rtc_gpio_pulldown_dis)(pin));
#else
    // ESP-IDF would now pull the pin away from the level it waits for, against
    // the pull that a contact needs. The hold keeps ours, and ends at the wake.
    return worked("wake pin", gpio_hold_en(pin)) &&
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
           worked("wake pin",
                  esp_sleep_enable_gpio_wakeup_on_hp_periph_powerdown(
                      input.pin_bit_mask, static_cast<esp_sleep_gpio_wake_up_mode_t>(next)));
#else
           worked("wake pin", esp_deep_sleep_enable_gpio_wakeup(
                                  input.pin_bit_mask,
                                  static_cast<esp_deepsleep_gpio_wake_up_mode_t>(next)));
#endif
#endif
  }

  nvs_handle_t nvs_ = 0;
  std::optional<Mac> peer_;
};

}  // namespace

DevicePort& esp32_port() {
  static Esp32Port port;
  return port;
}

}  // namespace e2m

#endif
