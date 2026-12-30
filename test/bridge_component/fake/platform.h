// What the component uses of ESPHome and ESP-IDF, on a simulated chip. It behaves as in ESPHome 2026.12.2 where the
// component depends on it. The other headers in this folder only lead here.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "espnow2mqtt/protocol.h"

using esp_err_t = int;
using nvs_handle_t = uint32_t;

constexpr esp_err_t ESP_OK = 0;
constexpr esp_err_t ESP_FAIL = -1;
constexpr esp_err_t ESP_ERR_OTA_VALIDATE_FAILED = 0x1503;
constexpr esp_err_t ESP_ERR_INVALID_STATE = 0x103;
constexpr esp_err_t ESP_ERR_NVS_NOT_FOUND = 0x1102;
constexpr esp_err_t ESP_ERR_NVS_NOT_ENOUGH_SPACE = 0x1105;
constexpr esp_err_t ESP_ERR_NVS_KEY_TOO_LONG = 0x1109;
constexpr esp_err_t ESP_ERR_NVS_INVALID_LENGTH = 0x110c;

// Thrown where the real chip starts again
struct Restart {
  const char *why;
};

#define RTC_NOINIT_ATTR
#define __NOINIT_ATTR

inline constexpr e2m::Mac BRIDGE_MAC = {0x34, 0x85, 0x18, 0x0D, 0x0E, 0x0F};

// Everything outside the bridge's program: what survives its restart, and what the tests do to it
struct Chip {
  using Blobs = std::map<std::string, e2m::Bytes>;  // "namespace/key"

  uint64_t now = 0;
  e2m::Mac mac = BRIDGE_MAC;

  Blobs flash;    // committed
  Blobs written;  // gone after a restart, unless committed
  size_t flash_entries = 112 * 126;
  std::function<bool(const std::string &key)> write_fails = [](const std::string &) { return false; };

  // A power cut, that many effects from now. Negative for never.
  int cut_after = -1;
  void effect() {
    if (this->cut_after >= 0 && this->cut_after-- == 0) {
      this->restarted_itself = false;
      throw Restart{"power cut"};
    }
  }
  bool restarted_itself = false;  // the last start came from the program, not from the power

  std::map<int, bool> pins;     // the outputs, with their level
  std::map<int, std::vector<uint8_t>> colors;  // what the color LEDs got last. They keep it without the bridge
  bool rmt_paused{true};  // long enough since the last color
  bool rmt_fails{false};
  uint64_t claimed{0x3f000};    // the flash's pins, and every output since the start

  std::optional<float> temperature{41.6f};  // none if the sensor can't be read
  bool temperature_fails{false};  // already at the start

  // The radio
  struct Received {
    e2m::Mac from, to;
    e2m::Bytes bytes;
    int rssi;
  };
  std::vector<Received> on_air;  // to the bridge
  std::function<void(const e2m::Frame &)> transmit;
  std::set<e2m::Mac> peers;
  size_t most_peers = 0;
  std::map<e2m::Mac, int> rates;  // of the peers with a higher one than usual
  int highest_rate = 3;           // that arrives, as in wifi_phy_rate_t. Long Range mode always does
  bool send_reports = true;
  std::function<bool(const e2m::Frame &)> loses;
  bool arrives(const e2m::Frame &frame) const {
    const auto rate = this->rates.find(frame.to);
    return !(this->loses && this->loses(frame)) &&
           (rate == this->rates.end() || rate->second <= this->highest_rate || this->sends_long_range(frame));
  }

  bool radio_on = false;
  uint8_t modes = 0;  // as in esp_wifi_set_protocol()
  bool has_long_range() const { return (this->modes & 8) != 0; }
  bool sends_long_range(const e2m::Frame &frame) const {
    const auto rate = this->rates.find(frame.to);
    return rate != this->rates.end() && rate->second == 0x29;
  }

  // The broker
  struct Message {
    std::string topic, payload;
    int qos;
    bool retain;
  };
  bool broker_up = true;
  bool wifi_up = true;  // only for what asks ESPHome
  bool publish_fails = false;
  // The broker takes longer than a second to confirm. ESP-IDF's client then sends a message with QoS 1 again, and the
  // broker passes on both.
  bool confirms_late = false;
  // The connection is dead, but nobody has noticed yet, so a publish seems to work. With QoS 1, it goes out later.
  bool connection_dead = false;
  // The next publish finds that the connection is gone. With QoS 1, ESP-IDF's client keeps the message and says that it
  // failed, so ESPHome's client publishes it again, and both go out after the reconnect.
  bool connection_breaks = false;
  std::map<std::string, std::string> retained;
  std::vector<Message> published;  // by the bridge
  std::vector<Message> outbox;  // for after the reconnect
  std::deque<Message> to_client;
  std::set<std::string> client_topics;
  size_t double_subscriptions = 0;  // ESPHome calls back once for each

  uint8_t router_channel = 6;
  bool ethernet = false;  // a network cable instead of Wi-Fi

  // The USB cable, for a bridge that has one instead of Wi-Fi
  bool usb = false;
  bool cable = true;
  bool computer_reads = true;
  std::deque<uint8_t> usb_to_bridge, usb_to_computer;
  std::function<void()> millisecond;  // everything else, while the bridge waits
  uint8_t channel = 1;
  uint8_t channels = 11;  // that the country of the driver allows
  bool country_fails = false;
  int8_t max_tx_power = 80;  // in quarters of a dBm

  // The Wi-Fi networks around the bridge
  struct Network {
    e2m::Mac mac;
    uint8_t channel;
    int8_t rssi;
    int second = 0;  // the other half of 40 MHz: 1 above, -1 below
  };
  std::vector<Network> networks;
  bool scan_fails = false;
  bool scan_hangs = false;  // the driver never says that it is done
  bool away = false;        // on another channel, until the bridge returns
  std::vector<uint8_t> scanned;
  uint64_t scan_ends = 0;  // 0 while there is none
  std::deque<Network> heard;

  // A firmware is any text that starts with "firmware ", and then has its version
  std::string version = "1.2.3";
  std::string new_firmware;  // the last update, for after a restart
  // What is in each app partition. The image of a firmware ends with its first line, if it has one
  std::map<uint32_t, std::string> apps;
  bool crashes_on_read = false;  // of an app partition
  bool loses_power_on_read = false;
  bool crashed = false;

  // Which app partition runs, and which one starts next
  uint32_t app = 0x10, next_app = 0x10;
  bool other_app_works = true;

  // Of the server at BROKER_HOST. Empty takes any login.
  std::string broker_user, broker_password;
  std::vector<std::string> trials;  // the hosts that the bridge tried a login on
  bool api_has_key = true;

  std::vector<std::string> log;

  size_t used_entries() const {
    size_t used = 0;
    for (const auto &[key, value] : this->written)
      used += value.size() <= 8 ? 1 : 2 + (value.size() + 31) / 32;
    return used;
  }
};
extern Chip chip;

// What the broker does. The first one returns false if it can't be reached.
bool broker_publish(const Chip::Message &message);
void broker_subscribe(const std::string &topic);

// esp_partition.h and esp_ota_ops.h

enum esp_partition_type_t { ESP_PARTITION_TYPE_APP };
enum esp_partition_subtype_t : uint32_t { ESP_PARTITION_SUBTYPE_APP_OTA_0 = 0x10, ESP_PARTITION_SUBTYPE_APP_OTA_1 };
struct esp_partition_t {
  esp_partition_subtype_t subtype;
  uint32_t address = 0, size = 100000, erase_size = 4096;
};
const esp_partition_t *esp_partition_find_first(esp_partition_type_t type, esp_partition_subtype_t subtype,
                                                const char *label);
esp_err_t esp_partition_read(const esp_partition_t *partition, size_t offset, void *out, size_t size);
esp_err_t esp_partition_erase_range(const esp_partition_t *partition, size_t offset, size_t size);
const esp_partition_t *esp_ota_get_running_partition();
extern "C" esp_err_t esp_ota_set_boot_partition(const esp_partition_t *partition);

// esp_image_format.h

struct esp_partition_pos_t {
  uint32_t offset, size;
};
struct esp_image_metadata_t {
  uint32_t image_len;
};
esp_err_t esp_image_get_metadata(const esp_partition_pos_t *position, esp_image_metadata_t *image);

// nvs.h

struct nvs_stats_t {
  size_t available_entries;
};
struct nvs_entry_info_t {
  char key[16];
};
struct nvs_opaque_iterator_t {
  std::vector<std::string> keys;
};
using nvs_iterator_t = nvs_opaque_iterator_t *;
enum nvs_open_mode_t { NVS_READONLY, NVS_READWRITE };
enum nvs_type_t { NVS_TYPE_BLOB };

const char *esp_err_to_name(esp_err_t err);
esp_err_t nvs_open(const char *name, nvs_open_mode_t mode, nvs_handle_t *handle);
void nvs_close(nvs_handle_t handle);
esp_err_t nvs_commit(nvs_handle_t handle);
esp_err_t nvs_get_str(nvs_handle_t handle, const char *key, char *out, size_t *size);
esp_err_t nvs_set_str(nvs_handle_t handle, const char *key, const char *value);
esp_err_t nvs_get_blob(nvs_handle_t handle, const char *key, void *out, size_t *size);
esp_err_t nvs_set_blob(nvs_handle_t handle, const char *key, const void *data, size_t size);
esp_err_t nvs_get_u32(nvs_handle_t handle, const char *key, uint32_t *value);
esp_err_t nvs_set_u32(nvs_handle_t handle, const char *key, uint32_t value);
esp_err_t nvs_set_u8(nvs_handle_t handle, const char *key, uint8_t value);
esp_err_t nvs_get_u8(nvs_handle_t handle, const char *key, uint8_t *value);
esp_err_t nvs_erase_key(nvs_handle_t handle, const char *key);
esp_err_t nvs_erase_all(nvs_handle_t handle);
esp_err_t nvs_get_stats(const char *partition, nvs_stats_t *stats);
esp_err_t nvs_entry_find_in_handle(nvs_handle_t handle, nvs_type_t type, nvs_iterator_t *it);
esp_err_t nvs_entry_next(nvs_iterator_t *it);
esp_err_t nvs_entry_info(nvs_iterator_t it, nvs_entry_info_t *info);
void nvs_release_iterator(nvs_iterator_t it);

// The pins of an ESP32-C3

#define CONFIG_IDF_TARGET_ESP32C3 1
#define USB_INT_PHY0_DM_GPIO_NUM 18
#define USB_INT_PHY0_DP_GPIO_NUM 19
#define U0RXD_GPIO_NUM 20
#define U0TXD_GPIO_NUM 21
#define GPIO_NUM_MAX 22
#define GPIO_IS_VALID_OUTPUT_GPIO(pin) ((pin) >= 0 && (((1ULL << ((pin) & 63)) & 0x3FFFFF) != 0))
enum gpio_num_t : int {};
enum gpio_drive_cap_t { GPIO_DRIVE_CAP_2 };
inline bool esp_gpio_is_reserved(uint64_t mask) { return (chip.claimed & mask) != 0; }
inline uint64_t esp_gpio_revoke(uint64_t mask) { return std::exchange(chip.claimed, chip.claimed & ~mask); }

// driver/rmt_tx.h, for one LED at a time

#define SOC_RMT_SUPPORTED 1
#define SOC_RMT_MEM_WORDS_PER_CHANNEL 48
enum { RMT_CLK_SRC_DEFAULT };
struct rmt_tx_channel_config_t {
  gpio_num_t gpio_num;
  int clk_src;
  uint32_t resolution_hz;
  size_t mem_block_symbols, trans_queue_depth;
};
struct rmt_symbol_word_t {
  uint16_t duration0, level0, duration1, level1;
};
struct rmt_bytes_encoder_config_t {
  rmt_symbol_word_t bit0, bit1;
  struct {
    uint32_t msb_first;
  } flags;
};
struct rmt_transmit_config_t {
  int loop_count;
  struct {
    uint32_t queue_nonblocking;
  } flags;
};
struct FakeRmtChannel {
  int pin;
  bool enabled;
};
struct FakeRmtEncoder {
  rmt_bytes_encoder_config_t bits;
};
using rmt_channel_handle_t = FakeRmtChannel *;
using rmt_encoder_handle_t = FakeRmtEncoder *;
esp_err_t rmt_new_tx_channel(const rmt_tx_channel_config_t *config, rmt_channel_handle_t *channel);
esp_err_t rmt_new_bytes_encoder(const rmt_bytes_encoder_config_t *config, rmt_encoder_handle_t *encoder);
esp_err_t rmt_enable(rmt_channel_handle_t channel);
esp_err_t rmt_disable(rmt_channel_handle_t channel);
esp_err_t rmt_del_channel(rmt_channel_handle_t channel);
esp_err_t rmt_del_encoder(rmt_encoder_handle_t encoder);
esp_err_t rmt_transmit(rmt_channel_handle_t channel, rmt_encoder_handle_t encoder, const void *data, size_t size,
                       const rmt_transmit_config_t *config);
inline esp_err_t rmt_tx_wait_all_done(rmt_channel_handle_t channel, int timeout_ms) { return ESP_OK; }

// driver/temperature_sensor.h

struct temperature_sensor_config_t {
  int range_min;
  int range_max;
};
#define TEMPERATURE_SENSOR_CONFIG_DEFAULT(min, max) {min, max}
struct FakeTemperatureSensor {
  bool enabled;
};
using temperature_sensor_handle_t = FakeTemperatureSensor *;
esp_err_t temperature_sensor_install(const temperature_sensor_config_t *config, temperature_sensor_handle_t *sensor);
esp_err_t temperature_sensor_uninstall(temperature_sensor_handle_t sensor);
esp_err_t temperature_sensor_enable(temperature_sensor_handle_t sensor);
esp_err_t temperature_sensor_get_celsius(temperature_sensor_handle_t sensor, float *celsius);

// esp_system.h, esp_wifi.h and esp_now.h

inline uint32_t esp_get_free_heap_size() { return 150000; }

enum wifi_interface_t { WIFI_IF_STA };
esp_err_t esp_wifi_get_mac(wifi_interface_t interface, uint8_t *mac);
struct wifi_ap_record_t {
  uint8_t bssid[6];
  uint8_t primary;
  int second;
  int8_t rssi;
};
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t *router);
esp_err_t esp_wifi_set_max_tx_power(int8_t power);
esp_err_t esp_wifi_get_max_tx_power(int8_t *power);
#define WIFI_PROTOCOL_11B 1
#define WIFI_PROTOCOL_LR 8
esp_err_t esp_wifi_get_protocol(wifi_interface_t interface, uint8_t *modes);
esp_err_t esp_wifi_set_protocol(wifi_interface_t interface, uint8_t modes);

// A scan leaves the radio on the channel that it was for
enum wifi_second_chan_t { WIFI_SECOND_CHAN_NONE, WIFI_SECOND_CHAN_ABOVE, WIFI_SECOND_CHAN_BELOW };
enum wifi_scan_type_t { WIFI_SCAN_TYPE_ACTIVE, WIFI_SCAN_TYPE_PASSIVE };
struct wifi_scan_config_t {
  uint8_t channel;
  bool show_hidden;
  wifi_scan_type_t scan_type;
  struct {
    uint32_t passive;
  } scan_time;
};
// The radio takes no channel that its country doesn't have
enum wifi_country_policy_t { WIFI_COUNTRY_POLICY_AUTO, WIFI_COUNTRY_POLICY_MANUAL };
struct wifi_country_t {
  char cc[3];
  uint8_t schan;
  uint8_t nchan;
  wifi_country_policy_t policy;
};
esp_err_t esp_wifi_get_country(wifi_country_t *country);
esp_err_t esp_wifi_set_country(const wifi_country_t *country);
esp_err_t esp_wifi_set_channel(uint8_t channel, wifi_second_chan_t second);
esp_err_t esp_wifi_scan_start(const wifi_scan_config_t *config, bool block);
esp_err_t esp_wifi_scan_stop();
esp_err_t esp_wifi_scan_get_ap_record(wifi_ap_record_t *network);
esp_err_t esp_wifi_clear_ap_list();
// Lets a scan end
void run_wifi_scan();

// esp_event.h

inline constexpr const char *WIFI_EVENT = "WIFI_EVENT";
enum { WIFI_EVENT_SCAN_DONE = 1 };
esp_err_t esp_event_handler_register(const char *base, int32_t id,
                                     void (*handler)(void *arg, const char *base, int32_t id, void *data), void *arg);
bool esp_now_is_peer_exist(const uint8_t *mac);
int uart_read_bytes(int uart, void *bytes, uint32_t size, uint32_t ticks_to_wait);
#define ESP_NOW_MAX_DATA_LEN_V2 1470
enum wifi_phy_mode_t { WIFI_PHY_MODE_LR, WIFI_PHY_MODE_11B };
enum wifi_phy_rate_t {
  WIFI_PHY_RATE_1M_L = 0,
  WIFI_PHY_RATE_2M_L = 1,
  WIFI_PHY_RATE_5M_L = 2,
  WIFI_PHY_RATE_11M_L = 3,
  WIFI_PHY_RATE_LORA_250K = 0x29,
};
struct esp_now_rate_config_t {
  wifi_phy_mode_t phymode;
  wifi_phy_rate_t rate;
};
esp_err_t esp_now_set_peer_rate_config(const uint8_t *mac, esp_now_rate_config_t *config);

// ESP-IDF's mqtt_client.h. A client reports its first event when the main loop runs again.

inline constexpr const char *BROKER_HOST = "192.0.2.10";
using esp_event_base_t = const char *;
enum esp_mqtt_event_id_t {
  MQTT_EVENT_ANY = -1,
  MQTT_EVENT_ERROR = 0,
  MQTT_EVENT_CONNECTED,
  MQTT_EVENT_DISCONNECTED,
  MQTT_EVENT_BEFORE_CONNECT,
};
enum esp_mqtt_error_type_t {
  MQTT_ERROR_TYPE_NONE,
  MQTT_ERROR_TYPE_TCP_TRANSPORT,
  MQTT_ERROR_TYPE_CONNECTION_REFUSED,
};
enum esp_mqtt_connect_return_code_t {
  MQTT_CONNECTION_ACCEPTED,
  MQTT_CONNECTION_REFUSE_PROTOCOL,
  MQTT_CONNECTION_REFUSE_ID_REJECTED,
  MQTT_CONNECTION_REFUSE_SERVER_UNAVAILABLE,
  MQTT_CONNECTION_REFUSE_BAD_USERNAME,
  MQTT_CONNECTION_REFUSE_NOT_AUTHORIZED,
};
enum esp_mqtt_transport_t { MQTT_TRANSPORT_UNKNOWN, MQTT_TRANSPORT_OVER_TCP };
struct esp_mqtt_error_codes_t {
  esp_mqtt_error_type_t error_type;
  esp_mqtt_connect_return_code_t connect_return_code;
};
struct esp_mqtt_event_t {
  esp_mqtt_error_codes_t *error_handle;
};
using esp_mqtt_event_handle_t = esp_mqtt_event_t *;
using esp_event_handler_t = void (*)(void *arg, esp_event_base_t base, int32_t id, void *data);
struct esp_mqtt_client_config_t {
  struct {
    struct {
      const char *hostname;
      esp_mqtt_transport_t transport;
      uint32_t port;
    } address;
  } broker;
  struct {
    const char *username;
    const char *client_id;
    struct {
      const char *password;
    } authentication;
  } credentials;
  struct {
    int timeout_ms;
    bool disable_auto_reconnect;
  } network;
};
struct esp_mqtt_client {
  esp_mqtt_client_config_t config;
  esp_event_handler_t handler;
  void *arg;
  bool started;
};
using esp_mqtt_client_handle_t = esp_mqtt_client *;
esp_mqtt_client_handle_t esp_mqtt_client_init(const esp_mqtt_client_config_t *config);
esp_err_t esp_mqtt_client_register_event(esp_mqtt_client_handle_t client, esp_mqtt_event_id_t event,
                                         esp_event_handler_t handler, void *arg);
esp_err_t esp_mqtt_client_start(esp_mqtt_client_handle_t client);
esp_err_t esp_mqtt_client_destroy(esp_mqtt_client_handle_t client);
// Lets the clients run
void run_mqtt_clients();

// esphome/core

#define USE_API_NOISE
#define USE_ESPNOW2MQTT_OWN_CHANNEL
#define USE_ESPNOW2MQTT_USB
#define USE_OTA
#define ESPHOME_PROJECT_VERSION chip.version
#define ESPHOME_VARIANT "ESP32-C3"
void write_log(char level, const char *format, ...) __attribute__((format(printf, 2, 3)));
#define ESP_LOGE(tag, ...) write_log('E', __VA_ARGS__)
#define ESP_LOGW(tag, ...) write_log('W', __VA_ARGS__)
#define ESP_LOGI(tag, ...) write_log('I', __VA_ARGS__)
#define ESP_LOGD(tag, ...) write_log('D', __VA_ARGS__)
#define ESP_LOGCONFIG(tag, ...) write_log('C', __VA_ARGS__)
#define LOG_STR_ARG(s) (s)
#define ONOFF(b) ((b) ? "ON" : "OFF")
#define LOG_PIN(prefix, pin) ((void) (pin))

namespace esphome {

inline uint32_t millis() { return static_cast<uint32_t>(chip.now); }
inline uint32_t micros() { return static_cast<uint32_t>(chip.now * 1000); }
inline uint64_t millis_64() { return chip.now; }
inline void delay(uint32_t ms) {
  for (; ms > 0; ms--) {
    chip.now++;
    if (chip.millisecond)
      chip.millisecond();
  }
}
inline void delayMicroseconds(uint32_t us) {
  if (us >= 280)  // what the newest WS2812 needs
    chip.rmt_paused = true;
}
inline uint32_t random_uint32() { return static_cast<uint32_t>(chip.now * 2654435761u); }

constexpr size_t MAC_ADDRESS_PRETTY_BUFFER_SIZE = 18;
char *format_mac_addr_upper(const uint8_t *mac, char *output);
bool parse_hex(const char *str, uint8_t *data, size_t count);

namespace setup_priority {
inline constexpr float HARDWARE = 800.0f;
inline constexpr float AFTER_WIFI = 200.0f;
inline constexpr float LATE = -100.0f;
}

template<typename T> class Parented {
 public:
  void set_parent(T *parent) { this->parent_ = parent; }

 protected:
  T *parent_{nullptr};
};

enum esp_reset_reason_t {
  ESP_RST_POWERON,
  ESP_RST_EXT,
  ESP_RST_SW,
  ESP_RST_PANIC,
  ESP_RST_BROWNOUT,
  ESP_RST_USB,
  ESP_RST_JTAG,
};
inline esp_reset_reason_t esp_reset_reason() {
  if (chip.crashed)
    return ESP_RST_PANIC;
  return chip.restarted_itself ? ESP_RST_SW : ESP_RST_POWERON;
}

class Component {
 public:
  virtual ~Component() = default;
  virtual void setup() {}
  virtual void loop() {}
  virtual void dump_config() {}
  virtual void on_safe_shutdown() {}
  virtual float get_setup_priority() const { return 0; }
  void mark_failed() { this->failed_ = true; }
  bool is_failed() const { return this->failed_; }
  // Called by the simulation, not by the component. ESPHome drops the timers of a component that has failed.
  void run_timeouts() {
    if (!this->failed_ && this->timeout_ && chip.now >= this->timeout_at_)
      std::exchange(this->timeout_, nullptr)();
  }

 protected:
  void set_timeout(uint32_t ms, std::function<void()> callback) {
    this->timeout_at_ = chip.now + ms;
    this->timeout_ = std::move(callback);
  }

 private:
  uint64_t timeout_at_{0};
  std::function<void()> timeout_;
  bool failed_{false};
};


namespace gpio {
enum Flags : uint8_t { FLAG_NONE = 0, FLAG_OUTPUT = 2 };
}

class GPIOPin {
 public:
  virtual void setup() = 0;
  virtual void digital_write(bool value) = 0;
};

class InternalGPIOPin final : public GPIOPin {
 public:
  void set_pin(gpio_num_t pin) { this->pin_ = pin; }
  void set_inverted(bool inverted) { this->inverted_ = inverted; }
  void set_drive_strength(gpio_drive_cap_t strength) {}
  void set_flags(gpio::Flags flags) { this->flags_ = flags; }
  void setup() override {
    if (this->flags_ == gpio::FLAG_OUTPUT)
      chip.claimed |= 1ULL << this->pin_;
    this->pin_mode(this->flags_);
  }
  void pin_mode(gpio::Flags flags) {
    chip.effect();
    if (flags == gpio::FLAG_OUTPUT) {
      chip.pins[this->pin_] = false;
    } else {
      chip.pins.erase(this->pin_);
    }
  }
  void digital_write(bool value) override {
    if (chip.pins.count(this->pin_) > 0)
      chip.pins[this->pin_] = value != this->inverted_;
  }

 private:
  int pin_{0};
  bool inverted_{false};
  gpio::Flags flags_{gpio::FLAG_NONE};
};

class HighFrequencyLoopRequester {
 public:
  void set(bool active) { this->active = active; }
  bool active{false};
};

class StringRef {
 public:
  StringRef(const char *s, size_t n) : base_(s), len_(n) {}
  const char *c_str() const { return this->base_; }
  size_t size() const { return this->len_; }
  bool starts_with(const char *prefix) const {
    return std::string_view(this->base_, this->len_).substr(0, strlen(prefix)) == prefix;
  }

 private:
  const char *base_;
  size_t len_;
};

/// The timers that belong to no component, so they also run for one that has failed
class Scheduler {
 public:
  void set_timeout(const void *, uint32_t ms, std::function<void()> callback) {
    this->timeout_at_ = chip.now + ms;
    this->timeout_ = std::move(callback);
  }
  // Called by the simulation
  void run() {
    if (this->timeout_ && chip.now >= this->timeout_at_)
      std::exchange(this->timeout_, nullptr)();
  }
  void clear() { this->timeout_ = nullptr; }

 private:
  uint64_t timeout_at_{0};
  std::function<void()> timeout_;
};

class Application {
 public:
  [[noreturn]] void safe_reboot();
  void feed_wdt() {}
  Scheduler scheduler;
  void wake_loop_threadsafe() { this->wake_requested = true; }
  bool wake_requested{false};
  Component *usb_connection{nullptr};
  StringRef get_name() const { return {"espnow2mqtt", 11}; }
};
extern Application App;

namespace api {

struct NoiseContext {
  bool has_psk() const { return chip.api_has_key; }
};
struct APIServer {
  NoiseContext get_noise_ctx() const { return {}; }
};
extern APIServer *global_api_server;

}  // namespace api

namespace logger {

class Logger {
 public:
  size_t console_write(const uint8_t *data, size_t size);
  uint32_t get_baud_rate() const { return 115200; }
  int get_uart_num() const { return 0; }
};
extern Logger *global_logger;

}  // namespace logger

namespace ota {

enum OTAState { OTA_COMPLETED, OTA_STARTED, OTA_IN_PROGRESS, OTA_ABORT, OTA_ERROR };
enum OTAResponseTypes {
  OTA_RESPONSE_OK = 0x00,
  OTA_RESPONSE_ERROR_MAGIC = 0x80,
  OTA_RESPONSE_ERROR_WRITING_FLASH = 0x83,
  OTA_RESPONSE_ERROR_UPDATE_END = 0x84,
  OTA_RESPONSE_ERROR_ESP32_NOT_ENOUGH_SPACE = 0x89,
  OTA_RESPONSE_ERROR_MD5_MISMATCH = 0x8B,
  OTA_RESPONSE_ERROR_UPDATE_BUSY = 0x95,
  OTA_RESPONSE_ERROR_UNKNOWN = 0xFF,
};

class OTAComponent : public Component {};

class OTABackend {
 public:
  static constexpr size_t SPACE = 100000;

  OTAResponseTypes begin(size_t size) { return size > SPACE ? OTA_RESPONSE_ERROR_ESP32_NOT_ENOUGH_SPACE : OTA_RESPONSE_OK; }
  void set_update_md5(const char *md5) { this->md5_ = md5; }
  OTAResponseTypes write(uint8_t *data, size_t size);
  OTAResponseTypes end();
  void abort() { this->written_.clear(); }

 private:
  std::string md5_, written_;
};
using OTABackendPtr = std::unique_ptr<OTABackend>;
std::string md5_of(const std::string &data);  // as hex
inline OTABackendPtr make_ota_backend() { return std::make_unique<OTABackend>(); }

}  // namespace ota

namespace mqtt {

enum class MQTTClientDisconnectReason { TCP_DISCONNECTED };

struct MQTTMessage {
  std::string topic;
  std::string payload;
  uint8_t qos;
  bool retain;
};

class MQTTClientComponent {
 public:
  bool is_connected() const { return this->connected_; }
  void set_on_connect(std::function<void(bool)> callback) { this->on_connect_ = std::move(callback); }
  void set_on_disconnect(std::function<void(MQTTClientDisconnectReason)> callback) {
    this->on_disconnect_ = std::move(callback);
  }
  void subscribe(const std::string &topic, std::function<void(StringRef, StringRef)> callback, uint8_t qos = 0);
  void unsubscribe(const std::string &topic);
  bool publish(const std::string &topic, const std::string &payload, uint8_t qos = 0, bool retain = false);
  bool publish(const std::string &topic, const char *payload, size_t size, uint8_t qos = 0, bool retain = false) {
    return this->publish(topic, std::string(payload, size), qos, retain);
  }
  void set_birth_message(MQTTMessage &&message) { this->birth_ = std::move(message); }
  void set_last_will(MQTTMessage &&message) { this->will_ = std::move(message); }
  void set_shutdown_message(MQTTMessage &&message) { this->shutdown_ = std::move(message); }
  void disable_shutdown_message() { this->shutdown_.topic.clear(); }
  void on_shutdown() {
    if (!this->shutdown_.topic.empty())
      this->publish(this->shutdown_.topic, this->shutdown_.payload, 0, this->shutdown_.retain);
  }
  // What the broker does when the client is gone without a word
  void send_last_will();
  void loop();
  // Off until enable(), when the YAML has enable_on_boot: false
  void set_enable_on_boot(bool enable) { this->enabled_ = enable; }
  void enable() { this->enabled_ = true; }
  void disable() { this->enabled_ = false; }
  void set_broker_address(const std::string &address) { this->host = address; }
  void set_broker_port(uint16_t port) { this->port = port; }
  void set_reboot_timeout(uint32_t reboot_timeout) { this->reboot_timeout_ = reboot_timeout; }
  void set_username(const std::string &username) { this->username = username; }
  void set_password(const std::string &password) { this->password = password; }

  std::string host = BROKER_HOST;
  uint16_t port = 1883;
  std::string username, password;

 private:
  struct Subscription {
    std::string topic;
    std::function<void(StringRef, StringRef)> callback;
  };

  // A component that failed in setup() sets none of the callbacks
  std::function<void(bool)> on_connect_ = [](bool) {};
  std::function<void(MQTTClientDisconnectReason)> on_disconnect_ = [](MQTTClientDisconnectReason) {};
  std::vector<Subscription> subscriptions_;
  MQTTMessage birth_, will_, shutdown_;
  bool enabled_{true};
  bool connected_{false};
  uint64_t last_connected_{0};
  uint32_t reboot_timeout_{15 * 60 * 1000};
};
extern MQTTClientComponent *global_mqtt_client;

}  // namespace mqtt

namespace espnow {

struct ESPNowRecvInfo {
  const uint8_t *src_addr;
  const uint8_t *des_addr;
  struct RxControl {
    int rssi;
  } *rx_ctrl;
};

class ESPNowUnknownPeerHandler {
 public:
  virtual bool on_unknown_peer(const ESPNowRecvInfo &info, const uint8_t *data, uint16_t size) = 0;
};
class ESPNowReceivedPacketHandler {
 public:
  virtual bool on_receive(const ESPNowRecvInfo &info, const uint8_t *data, uint16_t size) = 0;
};
class ESPNowBroadcastHandler {
 public:
  virtual bool on_broadcast(const ESPNowRecvInfo &info, const uint8_t *data, uint16_t size) = 0;
};

inline const char *espnow_error_to_str(esp_err_t err) { return esp_err_to_name(err); }

// As firmware/bridge.yaml has it
static constexpr uint16_t ESPNOW_MAX_DATA_LEN = 1042;

class ESPNowComponent {
 public:
  using send_callback_t = std::function<void(esp_err_t)>;

  // Like the real one, it says nothing if the radio refuses
  void set_channel_from_action(uint8_t channel) { esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE); }
  uint8_t get_wifi_channel() { return chip.channel; }

  void register_unknown_peer_handler(ESPNowUnknownPeerHandler *handler) { this->unknown_peer_ = handler; }
  void register_receive_handler(ESPNowReceivedPacketHandler *handler) { this->receive_ = handler; }
  void register_broadcast_handler(ESPNowBroadcastHandler *handler) { this->broadcast_ = handler; }
  esp_err_t add_peer(const uint8_t *mac);
  esp_err_t del_peer(const uint8_t *mac);
  esp_err_t send(const uint8_t *mac, const std::vector<uint8_t> &payload, send_callback_t callback);
  void loop();
  // A frame, a send report and send() start the main loop at once. Otherwise it runs every 16 ms.
  bool wakes_loop() const {
    return !chip.on_air.empty() || (this->in_the_air_ ? chip.send_reports : !this->queue_.empty());
  }

 private:
  struct Outgoing {
    e2m::Frame frame;
    send_callback_t callback;
    bool arrives{true};
  };

  ESPNowUnknownPeerHandler *unknown_peer_{nullptr};
  ESPNowReceivedPacketHandler *receive_{nullptr};
  ESPNowBroadcastHandler *broadcast_{nullptr};
  std::deque<Outgoing> queue_;
  std::optional<Outgoing> in_the_air_;
};

}  // namespace espnow
}  // namespace esphome
