#include "espnow2mqtt.h"

#ifdef USE_ESP32

#include <esp_attr.h>
#include <esp_now.h>
#include <esp_system.h>
#include <esp_wifi.h>

#include <algorithm>
#include <cinttypes>
#include <iterator>
#include <utility>

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include "own_channel.h"

namespace esphome::espnow2mqtt {

static const char *const TAG = "espnow2mqtt";

// NVS layout: "epoch", "boots", "keys_state", "led", "led_pin" and "way_back" are u32, "antenna", "backup_key", "links" and "open_links" are blobs and "name" is a string. In the other namespace, each
// device has a blob under its MAC address: the key, then the encoded description. 32 devices with 4 KB each need 4256 entries, or 140 KB with the page that NVS keeps free.
// ESPHome's partition has 448 KB. In a third namespace, a device has a small blob while settings wait for it.
static constexpr const char *NVS_SETTINGS = "espnow2mqtt";
static constexpr const char *NVS_DEVICES = "e2m_devices";
static constexpr const char *NVS_WAITING = "e2m_waiting";
// The highest epoch that a boot may have used
static constexpr const char *NVS_EPOCH = "epoch";
static constexpr const char *NVS_BOOTS = "boots";
// Whose device keys are in flash. A new bridge has no value here.
static constexpr const char *NVS_KEYS = "keys_state";
static constexpr uint32_t KEYS_NONE = 0;
static constexpr uint32_t KEYS_RESTORING = 1;  // a part of a backup, not to be used
static constexpr uint32_t KEYS_OWN = 2;        // they count more than any backup, also if there are none left
static constexpr const char *NVS_CHANNEL = "channel";  // u32, also in own_channel.cpp
static constexpr const char *NVS_BACKUP_KEY = "backup_key";
static constexpr const char *NVS_NAME = "name";
static constexpr const char *NVS_LINKS = "links";
static constexpr const char *NVS_OPEN_LINKS = "open_links";
static constexpr size_t NVS_ENTRY_SIZE = 32;
// Left for the next epochs and for ESPHome, because a bridge that can't save its epoch is dead
static constexpr size_t NVS_SPARE_ENTRIES = 64;

// One in the air and the next one behind it, or each frame of an update would wait two loops for the one before
static constexpr uint8_t MAX_SENDING = 2;
#ifdef ESP_NOW_MAX_DATA_LEN_V2
static constexpr uint8_t WAYS =
    e2m::kFastRate | (espnow::ESPNOW_MAX_DATA_LEN >= e2m::kMaxLongFrame ? e2m::kLongChunks : 0);
#else
static constexpr uint8_t WAYS = 0;  // ESP-IDF before 5.4
#endif
static constexpr uint32_t SEND_TIMEOUT_MS = 10 * 1000;

// A start can fail once for a reason that is gone a minute later, such as a flash that isn't ready right after a power
// cut. So the bridge starts again by itself, a few times and later each time. Then it stays as it is until its power
// is off and on, because a broken board must not restart forever.
static constexpr uint32_t RETRY_START_MS[] = {60 * 1000, 5 * 60 * 1000, 15 * 60 * 1000};
// How many starts in a row have failed. A restart keeps this memory, and a power loss leaves anything in it, so it
// counts only together with its check and after a restart of our own.
#if CONFIG_SOC_RTC_FAST_MEM_SUPPORTED || CONFIG_SOC_RTC_SLOW_MEM_SUPPORTED
#define E2M_KEPT_OVER_RESTART RTC_NOINIT_ATTR
#else
#define E2M_KEPT_OVER_RESTART __NOINIT_ATTR  // the ESP32-C2 has no such memory
#endif
static E2M_KEPT_OVER_RESTART uint32_t failed_starts;
static E2M_KEPT_OVER_RESTART uint32_t failed_starts_check;
static constexpr uint32_t FAILED_STARTS_CHECK = 0xE2D1FA11;
// A button press must not act much later
static constexpr uint32_t MESSAGE_LIFETIME_MS = 30 * 1000;

// Above either limit, no frame and no command gets in
static constexpr size_t MAX_QUEUED = 32;
static constexpr size_t MAX_QUEUED_BYTES = 8 * 1024;

// Each takes about 150 bytes of RAM. Only a bridge on a cable can reach it, and only if Home Assistant's end is too old for
// filters
static constexpr size_t MAX_TOPICS = 352;

static constexpr uint32_t HEALTH_INTERVAL_MS = 60 * 1000;

// The LED says nothing about a start or a short break
static constexpr uint32_t CUT_OFF_MS = 15 * 1000;

// A device sends each frame several times, and one without a pairing never stops
static constexpr uint32_t IGNORED_INTERVAL_MS = 60 * 1000;
// Anyone can send from any address. Above this, repeats get a line each.
static constexpr size_t MAX_IGNORED = 64;

static constexpr const char *COMMAND_PREFIX = "espnow2mqtt/";
static constexpr const char *COMMAND_PART = "/set/";

static bool is_foreign(e2m::Error error) {
  return error == e2m::Error::BadMagic || error == e2m::Error::Truncated || error == e2m::Error::TooLarge;
}

// One subscription for all commands of a device
static bool is_filter(std::string_view topic) { return topic.ends_with('+'); }
static std::string filter_of(const std::string &topic) { return topic.substr(0, topic.rfind('/') + 1) + "+"; }

// Other topics of ours can be retained on purpose, such as the backup
static bool is_command(std::string_view topic) {
  return topic.starts_with(COMMAND_PREFIX) && topic.find(COMMAND_PART) != std::string_view::npos;
}

static size_t size_of(const e2m::Publish &message) { return message.topic.size() + message.payload.size(); }

// The name

void BridgeName::setup() {
  nvs_handle_t settings;
  if (!this->fixed_ && nvs_open(NVS_SETTINGS, NVS_READONLY, &settings) == ESP_OK) {
    char name[e2m::kMaxBridgeName + 1];
    size_t size = sizeof name;
    if (nvs_get_str(settings, NVS_NAME, name, &size) == ESP_OK && e2m::valid_bridge_name(name))
      this->name_ = name;
    nvs_close(settings);
  }
  // Every entity of every device uses this topic for its availability
  this->connection_->set_availability_topic(e2m::BridgeId({}, this->name_).topic(e2m::kAvailabilityPart));
}

bool Espnow2MqttComponent::save_name_(const std::string &name) {
  esp_err_t err = nvs_set_str(this->settings_, NVS_NAME, name.c_str());
  if (err == ESP_OK)
    err = nvs_commit(this->settings_);
  if (err != ESP_OK)
    ESP_LOGE(TAG, "Can't save the name %s: %s", name.c_str(), esp_err_to_name(err));
  return err == ESP_OK;
}

bool Espnow2MqttComponent::rename(const std::string &name) {
  this->rename_error_.clear();
  if (this->is_failed()) {
    this->rename_error_ = "The bridge can't use its flash or its radio. Its log says why";
  } else if (this->name_->is_fixed()) {
    this->rename_error_ = "The name is in the bridge's YAML, so change it there";
  } else if (!e2m::valid_bridge_name(name)) {
    this->rename_error_ = "A name has up to 32 of the characters a-z, 0-9 and _";
  } else if (!this->saved_devices_().empty()) {
    // Its backup would replace the one of the bridge that had the name
    this->rename_error_ = "Only a bridge without devices can take another name";
  } else if (this->save_setting_(NVS_KEYS, this->keys_ = KEYS_NONE) != ESP_OK || !this->save_name_(name)) {
    this->rename_error_ = "The bridge can't write to its flash";
  }
  if (!this->rename_error_.empty())
    return false;
  ESP_LOGI(TAG, "The bridge is now %s, restarting", name.c_str());
  // Not at once, so that the answer to the action gets out
  this->set_timeout(500, [] { App.safe_reboot(); });
  return true;
}

/// Pins that no chip has become 255, which the antenna refuses
static std::vector<uint8_t> to_pins(const std::vector<int32_t> &numbers) {
  std::vector<uint8_t> pins;
  for (const int32_t number : numbers)
    pins.push_back(number < 0 || number > UINT8_MAX ? UINT8_MAX : number);
  return pins;
}

bool Espnow2MqttComponent::switch_antenna_(const std::vector<int32_t> &low, const std::vector<int32_t> &high) {
  this->antenna_error_ = this->antenna_->set({to_pins(low), to_pins(high)});
  if (this->bridge_)
    this->carry_out_(this->bridge_->set_antenna(this->antenna_->kept()));
  return this->antenna_error_.empty();
}

bool Espnow2MqttComponent::prepare_switch() {
  this->switch_error_ =
      this->is_failed() ? "The bridge can't use its flash or its radio. Its log says why" : this->way_back_.leave();
  return this->switch_error_.empty();
}

#ifdef USE_ESPNOW2MQTT_OWN_CHANNEL
bool Espnow2MqttComponent::set_channel(int32_t channel) {
  const bool fits = channel >= 0 && channel <= UINT8_MAX;
  this->channel_error_ =
      this->is_failed() ? this->why_stay_on_channel() : this->connection_->own_channel()->set(fits ? channel : 0);
  return this->channel_error_.empty();
}

void Espnow2MqttComponent::scan_channels() {
  if (this->scans_)
    return;  // both get the same result
  this->scans_ = this->connection_->own_channel()->scan([this](const std::string &error) {
    this->scan_error_ = error;
    this->scans_ = false;
  });
}

std::vector<std::array<uint16_t, 3>> Espnow2MqttComponent::channel_loads() const {
  std::vector<std::array<uint16_t, 3>> loads;
  for (const e2m::ChannelLoad &load : this->connection_->own_channel()->loads())
    loads.push_back({load.channel, load.networks, load.busy});
  return loads;
}
#endif

bool Espnow2MqttComponent::leave_channel() {
  const auto is_frame = [](const Outgoing &waiting) { return std::holds_alternative<Answer>(waiting.item); };
  this->is_away_ = !this->sending_to_ && std::none_of(this->queue_.begin(), this->queue_.end(), is_frame);
  return this->is_away_;
}

void Espnow2MqttComponent::return_to_channel() {
  this->is_away_ = false;
  if (!this->queue_.empty())
    App.wake_loop_threadsafe();
}

void Espnow2MqttComponent::changed_channel() {
  if (this->power_)
    this->power_->changed_channel();
  this->bridge_->changed_channel();
  this->health_at_.reset();  // Home Assistant shows the channel from there
}

std::string Espnow2MqttComponent::why_stay_on_channel() const {
  if (!this->bridge_ || this->is_failed())
    return "The bridge can't use its flash or its radio. Its log says why";
  if (this->bridge_->is_pairing())
    return "The bridge is waiting for a new device to pair";
  if (this->bridge_->is_updating())
    return "A device is getting an update";
  return "";
}

void Espnow2MqttComponent::setup() {
  // ESP-NOW peers use the station interface, so this is the address that devices see
  esp_err_t err = esp_wifi_get_mac(WIFI_IF_STA, this->own_mac_.data());
  if (err == ESP_OK)
    err = this->open_flash_();
  if (err != ESP_OK) {
    // Sending without a new epoch would repeat nonces
    ESP_LOGE(TAG, "Setup failed, the flash or the radio does not work: %s", esp_err_to_name(err));
    // Otherwise Home Assistant shows a bridge that is online and does nothing
    this->connection_->give_up();
    this->mark_failed();
    this->retry_start_();
    return;
  }
  failed_starts_check = 0;

  this->bridge_.emplace(e2m::BridgeId(this->own_mac_, this->name_->get()), this->epoch_, millis_64(),
                        !this->name_->is_fixed());
  this->bridge_->can_send(WAYS);
  if (this->keys_lost_)
    this->bridge_->lost_all_keys();
  if (this->connection_->own_channel() != nullptr)
    this->power_.emplace().setup(this->settings_);
  this->led_.setup(this->settings_);
  this->way_back_.setup(this->settings_, this->connection_->is_cable());
  this->carry_out_(this->bridge_->set_led(this->led_.state()));
  this->carry_out_(this->bridge_->set_antenna(this->antenna_->kept()));
  if (this->temperature_.setup())
    this->bridge_->has_temperature();
  for (const e2m::Mac &mac : this->saved_devices_()) {
    if (auto saved = this->load_device_(mac)) {
      this->bridge_->restore({mac, std::move(*saved)}, this->load_settings_(mac));
      this->devices_at_boot_++;
    }
  }

  this->load_links_();
  this->connection_->set_has_other_work(this->bridge_->has_links());
  this->load_backup_key_();
  if (this->backup_key_)
    this->bridge_->enable_backup(*this->backup_key_, this->keys_ != KEYS_OWN);

  this->parent_->register_unknown_peer_handler(this);
  this->parent_->register_receive_handler(this);
  this->parent_->register_broadcast_handler(this);

  this->connection_->start(this);
#ifdef USE_MQTT
  if (this->login_)
    this->login_->setup(this->settings_);
#endif
}

void Espnow2MqttComponent::retry_start_() {
  const bool counts = esp_reset_reason() == ESP_RST_SW && failed_starts_check == (failed_starts ^ FAILED_STARTS_CHECK);
  const uint32_t failed = counts ? failed_starts : 0;
  if (failed >= std::size(RETRY_START_MS)) {
    ESP_LOGE(TAG, "The start failed %" PRIu32 " times in a row. Turn the power off and on to try again", failed + 1);
    return;
  }
  failed_starts = failed + 1;
  failed_starts_check = failed_starts ^ FAILED_STARTS_CHECK;
  ESP_LOGW(TAG, "Starting again in %" PRIu32 " minutes", RETRY_START_MS[failed] / 60000);
  // Not a timer of this component: ESPHome drops those of one that has failed
  App.scheduler.set_timeout(this, RETRY_START_MS[failed], [] { App.safe_reboot(); });
}

void Espnow2MqttComponent::dump_config() {
  char mac[MAC_ADDRESS_PRETTY_BUFFER_SIZE];
  format_mac_addr_upper(this->own_mac_.data(), mac);
  ESP_LOGCONFIG(TAG,
                "espnow2mqtt:\n"
                "  Name: %s\n"
                "  Bridge address: %s\n"
                "  Epoch: %" PRIu32 "\n"
                "  Devices at boot: %zu\n"
                "  Updates in long frames: %s\n"
                "  Backup: %s",
                this->name_->get().c_str(), mac, this->epoch_, this->devices_at_boot_,
                WAYS & e2m::kLongChunks ? "yes" : "no, they need 'max_payload_size: 1042' under 'espnow'",
                this->backup_key_ ? "on" : "off, no backup key");
  if (this->power_)
    this->power_->dump_config();
  this->led_.dump_config();
}

void Espnow2MqttComponent::loop() {
  if (this->sending_to_ && millis() - this->sending_since_ > SEND_TIMEOUT_MS) {
    // espnow loses a send report when its queue is full, and then never sends again
    ESP_LOGE(TAG, "ESP-NOW stopped sending, restarting");
    App.safe_reboot();
  }
#ifdef USE_MQTT
  if (this->login_)
    this->login_->loop();
#endif
  if (this->led_.loop(this->led_signal_()))
    this->carry_out_(this->bridge_->set_led(this->led_.state()));
  this->way_back_.loop(this->connection_->is_connected());
  this->drain_queue_();
  this->log_repeats_();
  // After a connect, each tick announces one device. It waits until the last one has left, to save RAM.
  if (this->queue_.empty() || !this->connection_->is_connected())
    this->carry_out_(this->bridge_->tick(millis_64()));
  if (this->bridge_->has_name() && (!this->health_at_ || millis() - *this->health_at_ >= HEALTH_INTERVAL_MS))
    this->publish_health_();
}

LedSignal Espnow2MqttComponent::led_signal_() {
  const bool network = this->connection_->has_network();
  if (network && this->connection_->is_connected()) {
    this->cut_off_since_.reset();
    return this->bridge_->is_pairing() ? LedSignal::PAIRING : LedSignal::NONE;
  }
  if (!this->cut_off_since_)
    this->cut_off_since_ = millis();
  if (millis() - *this->cut_off_since_ < CUT_OFF_MS)
    return LedSignal::NONE;
  return network ? LedSignal::NO_MQTT : LedSignal::NO_NETWORK;
}

#ifdef USE_MQTT

// The MQTT login

void Espnow2MqttComponent::on_api_client(StringRef info, StringRef address) {
  if (this->login_ && !this->is_failed() && info.starts_with("Home Assistant"))
    this->login_->on_home_assistant({address.c_str(), address.size()});
}

void Espnow2MqttComponent::connect_mqtt(std::string host, int32_t port, std::string username, std::string password) {
  if (this->login_ && !this->is_failed())
    this->login_->connect(std::move(host), port, std::move(username), std::move(password));
}

std::string Espnow2MqttComponent::mqtt_login_error() const {
  if (this->is_failed())
    return "The bridge can't use its flash or its radio. Its log says why";
  return this->login_ ? this->login_->error() : "This firmware has its MQTT login in the YAML";
}

#endif

// Inputs

bool Espnow2MqttComponent::handle_frame_(const espnow::ESPNowRecvInfo &info, const uint8_t *data, uint16_t size) {
  const e2m::ByteView frame(data, size);
  const auto header = e2m::peek_header(frame);
  if (!header && is_foreign(header.error()))
    return false;

  // The answer would go out on the bridge's own channel, where the device isn't. It sends the frame again.
  if (this->is_away_)
    return true;

  char source[MAC_ADDRESS_PRETTY_BUFFER_SIZE];
  format_mac_addr_upper(info.src_addr, source);
  if (this->is_queue_full_()) {
    // The device gets no answer and sends the frame again
    ESP_LOGD(TAG, "%s: dropped the frame, the queue is full", source);
    return true;
  }

  e2m::RadioInfo radio{.source = {}, .rssi = info.rx_ctrl->rssi};
  std::copy_n(info.src_addr, radio.source.size(), radio.source.begin());
  e2m::Effects effects = this->bridge_->receive(frame, radio, millis_64());
  this->log_ignored_(info.src_addr, effects);
  // It is on this channel for a moment only, or it has missed an answer
  const bool insists = header && (header->type == e2m::PacketType::PairReq ||
                                  header->type == e2m::PacketType::CodePairReq || header->tries > 0);
  this->carry_out_(std::move(effects), insists);
  return true;
}

void Espnow2MqttComponent::log_ignored_(const uint8_t *source, const e2m::Effects &effects) {
  const auto is_from_source = [&](const Ignored &ignored) {
    return std::equal(ignored.source.begin(), ignored.source.end(), source);
  };
  if (!effects.refused) {
    // It works now, so the older repeats would only confuse
    for (Ignored &ignored : this->ignored_) {
      if (is_from_source(ignored))
        ignored.repeats = 0;
    }
    return;
  }
  const e2m::Error reason = *effects.refused;
  const auto known = std::find_if(this->ignored_.begin(), this->ignored_.end(), [&](const Ignored &ignored) {
    return ignored.reason == reason && is_from_source(ignored);
  });
  // Such as "Refused ...: too far away"
  const bool in_news = std::any_of(effects.news.begin(), effects.news.end(), [&](const std::string &news) {
    return news.find(e2m::error_text(reason)) != std::string::npos;
  });
  if (known != this->ignored_.end()) {
    if (!in_news)
      known->repeats++;
    return;
  }
  if (!in_news) {
    char address[MAC_ADDRESS_PRETTY_BUFFER_SIZE];
    format_mac_addr_upper(source, address);
    ESP_LOGD(TAG, "%s: ignored a frame: %s", address, e2m::error_text(reason));
  }
  if (this->ignored_.size() >= MAX_IGNORED)
    return;
  Ignored ignored{.source = {}, .reason = reason, .since = millis(), .repeats = 0};
  std::copy_n(source, ignored.source.size(), ignored.source.begin());
  this->ignored_.push_back(ignored);
}

void Espnow2MqttComponent::log_repeats_() {
  const uint32_t now = millis();
  std::erase_if(this->ignored_, [&](Ignored &ignored) {
    if (now - ignored.since < IGNORED_INTERVAL_MS)
      return false;
    if (ignored.repeats == 0)
      return true;
    char address[MAC_ADDRESS_PRETTY_BUFFER_SIZE];
    format_mac_addr_upper(ignored.source.data(), address);
    ESP_LOGD(TAG, "%s: ignored %" PRIu32 " more in the last minute: %s", address, ignored.repeats,
             e2m::error_text(ignored.reason));
    ignored.since = now;
    ignored.repeats = 0;
    return false;
  });
}

// Never logs the payload: it can be the pairing code.
void Espnow2MqttComponent::on_mqtt_message(StringRef topic, StringRef payload) {
  // A state only updates the cache, and the queue may drop the nudges that follow
  if (this->is_queue_full_() && is_command({topic.c_str(), topic.size()})) {
    ESP_LOGW(TAG, "Lost a command on %s, the queue is full", topic.c_str());
    return;
  }
  e2m::Effects effects =
      this->bridge_->on_mqtt_message({topic.c_str(), topic.size()}, {payload.c_str(), payload.size()}, millis_64());
  if (effects.refused)
    ESP_LOGW(TAG, "Refused a command on %s: %s", topic.c_str(), e2m::error_text(*effects.refused));
  this->carry_out_(std::move(effects));
}

void Espnow2MqttComponent::on_mqtt_connect() {
  this->mqtt_away_ = false;
  this->carry_out_(this->bridge_->on_mqtt_connected(millis_64()));
}

void Espnow2MqttComponent::on_mqtt_disconnect() {
  this->bridge_->on_mqtt_disconnected();
  this->health_at_.reset();
  // An answer whose messages are stuck must not go out. The later ones have none.
  std::erase_if(this->queue_, [](const Outgoing &waiting) { return std::holds_alternative<Answer>(waiting.item); });
  this->mqtt_away_ = true;
  // ESPHome would subscribe again before subscribe_() can clear a retained message, and the claim topic must come after
  // the topics of the devices
  for (const char *part : {e2m::kPermitJoinPart, e2m::kPairingCodePart, e2m::kLedPart, e2m::kLinksPart, e2m::kClaimPart})
    this->unsubscribe_(this->bridge_->id().topic(part));
  // The next one may take other topics. The bridge asks for them again when it announces the devices.
  if (this->connection_->is_cable()) {
    for (const auto &topic : std::vector<std::string>(this->topics_)) {
      if (is_command(topic))
        this->unsubscribe_(topic);
    }
  }
}

void Espnow2MqttComponent::publish_health_() {
  this->health_at_ = millis();
  e2m::BridgeHealth health;
  health.uptime_s = static_cast<uint32_t>(millis_64() / 1000);
  health.boots = this->boots_;
  this->connection_->describe(health);
  if (health.wifi_rssi)
    this->keep_channel_(health.channel);
  health.free_heap = esp_get_free_heap_size();
  health.devices = this->bridge_->device_count();
  health.temperature = this->temperature_.read();
  health.low_power = this->has_low_power_();
  e2m::Message message = e2m::health_message(this->bridge_->id(), health);
  this->enqueue_message_({std::move(message.topic), std::move(message.payload), true, true});
}

bool Espnow2MqttComponent::has_low_power_() const {
  // A frame may be on its way with the other power
  if (this->power_)
    return this->power_->usual() == Power::LOW;
  // From WifiPower, or from the YAML
  int8_t power;
  return esp_wifi_get_max_tx_power(&power) == ESP_OK && power <= LOW_POWER;
}

// The devices of a bridge on Wi-Fi are on the router's channel. If it gets the firmware for a cable, it stays there,
// so that they don't have to search.
void Espnow2MqttComponent::keep_channel_(uint8_t channel) {
  uint32_t saved = 0;
  if (nvs_get_u32(this->settings_, NVS_CHANNEL, &saved) != ESP_OK || saved != channel)
    this->save_setting_(NVS_CHANNEL, channel);  // without it, the devices only have to search
}

// Effects

void Espnow2MqttComponent::carry_out_(e2m::Effects effects, bool insists) {
  if (effects.epoch) {
    const esp_err_t err = this->save_setting_(NVS_EPOCH, *effects.epoch);
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "Can't save the epoch, restarting: %s", esp_err_to_name(err));
      App.safe_reboot();
      return;
    }
    this->reserved_epoch_ = *effects.epoch;
  }
  if (effects.restore) {
    // Without it, the bridge stays as empty as it was and tries again after the next connect
    if (!this->restore_(*effects.restore))
      return;
    for (const auto &message : effects.publish)
      this->connection_->publish(message.topic, message.payload, message.retain);
    App.safe_reboot();
  }
  const bool full = this->is_queue_full_();
  bool saved = true;
  for (const auto &news : effects.news)
    ESP_LOGI(TAG, "%s", news.c_str());
  if (effects.led)
    this->led_.turn(*effects.led);
  if (effects.links) {
    this->save_links_(NVS_LINKS, *effects.links);
    this->connection_->set_has_other_work(this->bridge_->has_links());
  }
  if (effects.open_links)
    this->save_links_(NVS_OPEN_LINKS, *effects.open_links);
  if (effects.rename && this->save_name_(*effects.rename)) {
    this->connection_->leave_quietly();
    App.safe_reboot();
  }
  // Before the devices, so that a power cut can't leave the settings of an old pairing to a new one
  for (const auto &record : effects.settings)
    this->save_settings_(record);
  for (const auto &record : effects.save)
    saved &= this->save_device_(record);
  for (const auto &mac : effects.erase)
    this->erase_device_(mac);
  this->follow_topics_(effects);
  for (auto &message : effects.publish)
    this->enqueue_message_(std::move(message));
  // Without an answer the device sends its frame again, and a nudge repeats itself
  if (full || !saved)
    return;
  for (auto &frame : effects.send)
    this->queue_.push_back({Answer{std::move(frame), insists, {}}, millis()});
  // Or the frame waits up to 16 ms for the next loop, while a device on a battery keeps its radio on for it
  if (!effects.send.empty())
    App.wake_loop_threadsafe();
}

void Espnow2MqttComponent::follow_topics_(const e2m::Effects &effects) {
  if (!this->connection_->takes_filters()) {
    for (const auto &topic : effects.unsubscribe) {
      if (!is_filter(topic)) {
        this->unsubscribe_(topic);
      } else if (std::find(effects.subscribe.begin(), effects.subscribe.end(), topic) == effects.subscribe.end()) {
        for (const auto &command : std::vector<std::string>(this->topics_)) {
          if (filter_of(command) == topic)
            this->unsubscribe_(command);
        }
      }
    }
    for (const auto &topic : effects.clear)
      this->subscribe_(topic);
    for (const auto &topic : effects.subscribe) {
      if (!is_filter(topic))
        this->subscribe_(topic);
    }
    return;
  }
  for (const auto &topic : effects.unsubscribe)
    this->unsubscribe_(topic);
  // While we listen, clearing a topic would arrive as a command
  for (const auto &topic : effects.clear) {
    if (!this->listens_to_(filter_of(topic)))
      this->connection_->publish(topic, "", true);
  }
  for (const auto &topic : effects.subscribe)
    this->subscribe_(topic);
}

bool Espnow2MqttComponent::listens_to_(const std::string &topic) const {
  return std::find(this->topics_.begin(), this->topics_.end(), topic) != this->topics_.end();
}

void Espnow2MqttComponent::subscribe_(const std::string &topic) {
  // ESPHome keeps the topics over a lost connection and subscribes to them again
  if (this->listens_to_(topic))
    return;
  if (this->topics_.size() >= MAX_TOPICS) {
    ESP_LOGW(TAG, "Can't listen to %s, %zu topics are the limit", topic.c_str(), MAX_TOPICS);
    return;
  }
  // ESPHome doesn't tell which messages are retained. A retained command would run again and again: allow pairing at
  // every connect, or forget a device whenever it has paired.
  if (is_command(topic) && !is_filter(topic))
    this->connection_->publish(topic, "", true);
  this->connection_->subscribe(topic);
  this->topics_.push_back(topic);
}

void Espnow2MqttComponent::unsubscribe_(const std::string &topic) {
  auto found = std::find(this->topics_.begin(), this->topics_.end(), topic);
  if (found == this->topics_.end())
    return;
  this->topics_.erase(found);
  this->connection_->unsubscribe(topic);
}

// The queue

bool Espnow2MqttComponent::is_queue_full_() const {
  return this->queue_.size() >= MAX_QUEUED || this->queued_bytes_ >= MAX_QUEUED_BYTES;
}

void Espnow2MqttComponent::enqueue_message_(e2m::Publish message) {
  // A connection that comes and goes repeats the same messages, and only the last one of each matters
  std::erase_if(this->queue_, [&](const Outgoing &waiting) {
    const auto *other = std::get_if<e2m::Publish>(&waiting.item);
    if (!message.retain || other == nullptr || other->topic != message.topic || other->payload != message.payload)
      return false;
    this->queued_bytes_ -= size_of(*other);
    return true;
  });
  this->queued_bytes_ += size_of(message);
  this->queue_.push_back({std::move(message), millis()});
}

void Espnow2MqttComponent::drain_queue_() {
  for (auto next = this->queue_.begin(); next != this->queue_.end();) {
    const uint32_t age = millis() - next->since;
    if (const auto *message = std::get_if<e2m::Publish>(&next->item)) {
      // Only QoS 0. With QoS 1, ESP-IDF's client sends a message again if the confirmation takes longer than a second,
      // also behind a newer one. If the connection breaks during a publish, it keeps the message and yet says that it
      // failed. So events would come twice, and old values would replace new ones.
      if (!message->ordered && !message->retain && age >= MESSAGE_LIFETIME_MS) {
        ESP_LOGW(TAG, "Lost a message for %s, MQTT was away for too long", message->topic.c_str());
      } else if (this->mqtt_away_) {
        ++next;  // the frames behind it don't depend on it
        continue;
      } else if (!this->connection_->publish(message->topic, message->payload, message->retain)) {
        break;
      }
      this->queued_bytes_ -= size_of(*message);
    } else if (age < e2m::kRequestLifetimeMs) {
      auto &answer = std::get<Answer>(next->item);
      if (this->is_away_ || this->sending_ >= MAX_SENDING)
        break;
      if (this->sending_to_ && (*this->sending_to_ != answer.frame.to || this->sending_rate_ != answer.frame.rate ||
                                this->sending_power_ != this->power_of_(answer)))
        break;
      this->send_(std::move(answer));
    }
    next = this->queue_.erase(next);
  }
}

#ifdef ESP_NOW_MAX_DATA_LEN_V2
static void set_rate(const e2m::Mac &peer, e2m::Rate rate) {
  // All of 802.11b
  static constexpr wifi_phy_rate_t RATES[e2m::kRates] = {WIFI_PHY_RATE_1M_L, WIFI_PHY_RATE_5M_L, WIFI_PHY_RATE_11M_L};
  esp_now_rate_config_t config{};
  config.phymode = WIFI_PHY_MODE_11B;
  config.rate = RATES[static_cast<size_t>(rate)];
  const esp_err_t err = esp_now_set_peer_rate_config(peer.data(), &config);
  if (err != ESP_OK)  // the frames arrive as slowly as all others
    ESP_LOGD(TAG, "Can't change the rate: %s", esp_err_to_name(err));
}
#endif

Power Espnow2MqttComponent::power_of_(const Answer &answer) const {
  return answer.power.value_or(this->power_ ? this->power_->usual() : Power::FULL);
}

// Only from loop(): a peer added in handle_frame_() would make espnow deliver the frame a second time. One receiver at a
// time takes at most one peer slot.
void Espnow2MqttComponent::send_(Answer answer) {
  this->sending_since_ = millis();
  this->in_the_air_.push_back(std::move(answer));
  const e2m::Frame &frame = this->in_the_air_.back().frame;
  esp_err_t err = ESP_OK;
  if (this->sending_++ == 0) {
    this->sending_to_ = frame.to;
    this->peer_added_ = !esp_now_is_peer_exist(frame.to.data());
    if (this->peer_added_)
      err = this->parent_->add_peer(frame.to.data());
    this->sending_rate_ = frame.rate;
    this->sending_power_ = this->power_of_(this->in_the_air_.back());
    if (this->power_)
      this->power_->use(this->sending_power_);
    this->on_air_since_ = micros();
#ifdef ESP_NOW_MAX_DATA_LEN_V2
    if (frame.rate != e2m::Rate::Mbit1 && err == ESP_OK)
      set_rate(frame.to, frame.rate);
#endif
  }
  if (err == ESP_OK)
    err = this->parent_->send(frame.to.data(), frame.bytes,
                              [this](esp_err_t status) { this->on_sent_(status == ESP_OK); });
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Frame not sent: %s", LOG_STR_ARG(espnow::espnow_error_to_str(err)));
    this->in_the_air_.pop_back();
    this->finish_send_();
  }
}

void Espnow2MqttComponent::on_sent_(bool confirmed) {
  const uint32_t now = micros();
  Answer answer = std::move(this->in_the_air_.front());
  this->in_the_air_.pop_front();
  e2m::Frame &frame = answer.frame;
  // A higher rate fails for other reasons
  const bool compares = this->power_ && frame.rate == e2m::Rate::Mbit1;
  if (confirmed && compares)
    this->power_->confirmed(this->sending_power_);
  frame.rate = this->bridge_->sent(frame.to, frame.rate, now - this->on_air_since_, confirmed);
  this->on_air_since_ = now;
  // Only the last one, because the device takes the frames of an answer in order. If a later one arrives, it asks again
  // at once.
  const auto next = std::find_if(this->queue_.begin(), this->queue_.end(), [](const Outgoing &waiting) {
    return std::holds_alternative<Answer>(waiting.item);
  });
  const bool is_last = this->in_the_air_.empty() &&
                       (next == this->queue_.end() || std::get<Answer>(next->item).frame.to != frame.to);
  if (!confirmed && is_last && !this->is_away_) {
    if (frame.repeats > 0) {
      --frame.repeats;
      this->queue_.insert(next, {std::move(answer), millis()});
    } else if (compares && answer.insists) {
      answer.insists = false;
      answer.power = AnswerPower::other(this->sending_power_);
      this->queue_.insert(next, {std::move(answer), millis()});
    }
  }
  this->finish_send_();
}

void Espnow2MqttComponent::finish_send_() {
  if (--this->sending_ == 0) {
#ifdef ESP_NOW_MAX_DATA_LEN_V2
    if (this->sending_rate_ != e2m::Rate::Mbit1)
      set_rate(*this->sending_to_, e2m::Rate::Mbit1);
#endif
    if (this->peer_added_)
      this->parent_->del_peer(this->sending_to_->data());
    if (this->power_)
      this->power_->use(this->power_->usual());  // also for what the radio sends by itself
    this->sending_to_.reset();
  }
  if (!this->queue_.empty())
    App.wake_loop_threadsafe();
}

// Flash

esp_err_t Espnow2MqttComponent::open_flash_() {
  esp_err_t err = nvs_open(NVS_SETTINGS, NVS_READWRITE, &this->settings_);
  if (err == ESP_OK)
    err = nvs_open(NVS_DEVICES, NVS_READWRITE, &this->devices_);
  if (err == ESP_OK)
    err = nvs_open(NVS_WAITING, NVS_READWRITE, &this->waiting_);
  if (err != ESP_OK)
    return err;

  err = nvs_get_u32(this->settings_, NVS_EPOCH, &this->epoch_);
  if (err == ESP_ERR_NVS_NOT_FOUND) {
    // An earlier boot may have used the same epoch with these keys
    if (!this->saved_devices_().empty()) {
      ESP_LOGE(TAG, "The epoch is lost, so the keys are not safe any more. Without a backup, pair every device again");
      this->keys_lost_ = true;
    }
    err = this->erase_devices_();
    if (err == ESP_OK)
      err = this->save_setting_(NVS_KEYS, KEYS_NONE);
  } else if (err == ESP_OK) {
    err = nvs_get_u32(this->settings_, NVS_KEYS, &this->keys_);
    if (err == ESP_ERR_NVS_NOT_FOUND)
      err = ESP_OK;
    // The power failed during a restore, which starts over
    if (err == ESP_OK && this->keys_ == KEYS_RESTORING)
      err = this->erase_devices_();
  }
  this->reserved_epoch_ = this->epoch_ + e2m::kEpochBlock;
  if (err == ESP_OK)
    err = this->save_setting_(NVS_EPOCH, this->reserved_epoch_);
  if (err != ESP_OK)
    return err;
  // Earlier versions had one epoch per boot, and no other count
  if (nvs_get_u32(this->settings_, NVS_BOOTS, &this->boots_) != ESP_OK)
    this->boots_ = this->epoch_;
  this->boots_++;
  this->save_setting_(NVS_BOOTS, this->boots_);  // without it, only the count is wrong
  this->epoch_++;
  // The first pairing of an earlier version, or a power cut right after it
  if (this->keys_ == KEYS_NONE && !this->saved_devices_().empty())
    err = this->save_setting_(NVS_KEYS, this->keys_ = KEYS_OWN);
  return err;
}

esp_err_t Espnow2MqttComponent::save_setting_(const char *name, uint32_t value) {
  esp_err_t err = nvs_set_u32(this->settings_, name, value);
  return err == ESP_OK ? nvs_commit(this->settings_) : err;
}

esp_err_t Espnow2MqttComponent::erase_devices_() {
  esp_err_t err = nvs_erase_all(this->waiting_);
  if (err == ESP_OK)
    err = nvs_commit(this->waiting_);
  if (err == ESP_OK)
    err = nvs_erase_all(this->devices_);
  return err == ESP_OK ? nvs_commit(this->devices_) : err;
}

std::vector<e2m::Mac> Espnow2MqttComponent::saved_devices_() {
  std::vector<e2m::Mac> macs;
  nvs_iterator_t it = nullptr;
  esp_err_t err = nvs_entry_find_in_handle(this->devices_, NVS_TYPE_BLOB, &it);
  while (err == ESP_OK) {
    nvs_entry_info_t info;
    nvs_entry_info(it, &info);
    e2m::Mac mac;
    if (parse_hex(info.key, mac.data(), mac.size()))
      macs.push_back(mac);
    err = nvs_entry_next(&it);
  }
  nvs_release_iterator(it);
  return macs;
}

std::optional<e2m::SavedDevice> Espnow2MqttComponent::load_device_(const e2m::Mac &mac) {
  const std::string name = e2m::mac_text(mac);
  e2m::SavedDevice saved;
  size_t size = 0;
  esp_err_t err = nvs_get_blob(this->devices_, name.c_str(), nullptr, &size);
  if (err == ESP_ERR_NVS_NOT_FOUND)
    return std::nullopt;
  e2m::Bytes blob(size);
  if (err == ESP_OK)
    err = nvs_get_blob(this->devices_, name.c_str(), blob.data(), &size);
  if (err == ESP_OK && size < saved.key.bytes.size())
    err = ESP_ERR_NVS_INVALID_LENGTH;
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Can't read %s from flash: %s", name.c_str(), esp_err_to_name(err));
    return std::nullopt;
  }
  const auto description = blob.begin() + saved.key.bytes.size();
  std::copy(blob.begin(), description, saved.key.bytes.begin());
  saved.description.assign(description, blob.end());
  return saved;
}

esp_err_t Espnow2MqttComponent::check_room_(size_t blob_size) {
  nvs_stats_t stats;
  esp_err_t err = nvs_get_stats(nullptr, &stats);
  if (err == ESP_OK && stats.available_entries < blob_size / NVS_ENTRY_SIZE + NVS_SPARE_ENTRIES)
    err = ESP_ERR_NVS_NOT_ENOUGH_SPACE;
  return err;
}

bool Espnow2MqttComponent::save_device_(const e2m::DeviceRecord &record) {
  const std::string name = e2m::mac_text(record.mac);
  const auto &key = record.saved.key.bytes;
  e2m::Bytes blob(key.begin(), key.end());
  blob.insert(blob.end(), record.saved.description.begin(), record.saved.description.end());

  esp_err_t err = this->check_room_(blob.size());
  if (err == ESP_OK)
    err = nvs_set_blob(this->devices_, name.c_str(), blob.data(), blob.size());
  if (err == ESP_OK)
    err = nvs_commit(this->devices_);
  // After the device, because a bridge that owns no keys would overwrite the backup with nothing
  if (err == ESP_OK && this->keys_ != KEYS_OWN)
    err = this->save_setting_(NVS_KEYS, this->keys_ = KEYS_OWN);
  if (err == ESP_OK)
    return true;

  ESP_LOGE(TAG, "Can't save %s: %s", name.c_str(), esp_err_to_name(err));
  // A lost description costs nothing, because the bridge asks the device for it after the next boot. But the device
  // must not hear that its new key works while the flash has another one. Only a restart takes the key back.
  const auto in_flash = this->load_device_(record.mac);
  if (!in_flash || in_flash->key.bytes != key)
    App.safe_reboot();
  return false;
}

void Espnow2MqttComponent::erase_device_(const e2m::Mac &mac) {
  this->save_settings_({mac, {}});
  const std::string name = e2m::mac_text(mac);
  esp_err_t err = nvs_erase_key(this->devices_, name.c_str());
  if (err == ESP_OK)
    err = nvs_commit(this->devices_);
  if (err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND)
    return;
  // Home Assistant must not show a device as gone that comes back at the next boot
  ESP_LOGE(TAG, "Can't erase %s: %s", name.c_str(), esp_err_to_name(err));
  App.safe_reboot();
}

e2m::Bytes Espnow2MqttComponent::load_settings_(const e2m::Mac &mac) {
  const std::string name = e2m::mac_text(mac);
  size_t size = 0;
  if (nvs_get_blob(this->waiting_, name.c_str(), nullptr, &size) != ESP_OK)
    return {};
  e2m::Bytes settings(size);
  if (nvs_get_blob(this->waiting_, name.c_str(), settings.data(), &size) != ESP_OK)
    return {};
  return settings;
}

void Espnow2MqttComponent::save_settings_(const e2m::SettingsRecord &record) {
  const std::string name = e2m::mac_text(record.mac);
  esp_err_t err = ESP_OK;
  if (!record.settings.empty()) {
    err = this->check_room_(record.settings.size());
    if (err == ESP_OK)
      err = nvs_set_blob(this->waiting_, name.c_str(), record.settings.data(), record.settings.size());
    if (err != ESP_OK)
      ESP_LOGW(TAG, "Can't save the settings for %s, a restart would lose them: %s", name.c_str(), esp_err_to_name(err));
  }
  // An older setting must not come back after a restart
  if (record.settings.empty() || err != ESP_OK)
    err = nvs_erase_key(this->waiting_, name.c_str());
  if (err == ESP_OK)
    err = nvs_commit(this->waiting_);
  if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND)
    ESP_LOGE(TAG, "Can't erase the old settings for %s: %s", name.c_str(), esp_err_to_name(err));
}

void Espnow2MqttComponent::load_links_() {
  auto load = [this](const char *key) -> std::string {
    size_t size = 0;
    if (nvs_get_blob(this->settings_, key, nullptr, &size) != ESP_OK)
      return "";
    std::string text(size, '\0');
    return nvs_get_blob(this->settings_, key, text.data(), &size) == ESP_OK ? text : "";
  };
  this->bridge_->restore_links(load(NVS_LINKS), load(NVS_OPEN_LINKS));
}

void Espnow2MqttComponent::save_links_(const char *key, const std::string &links) {
  esp_err_t err = this->check_room_(links.size());
  if (err == ESP_OK)
    err = nvs_set_blob(this->settings_, key, links.data(), links.size());
  // Without the new list, an old one must not come back while MQTT is away
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Can't save the links, a restart forgets them until MQTT is back: %s", esp_err_to_name(err));
    nvs_erase_key(this->settings_, key);
  }
  nvs_commit(this->settings_);
}

// Backup

void Espnow2MqttComponent::load_backup_key_() {
  if (this->config_backup_key_ != nullptr) {
    if (auto key = e2m::parse_backup_key(this->config_backup_key_))
      this->backup_key_ = *key;
    return;
  }
  e2m::BackupKey key;
  size_t size = key.size();
  if (nvs_get_blob(this->settings_, NVS_BACKUP_KEY, key.data(), &size) == ESP_OK && size == key.size())
    this->backup_key_ = key;
}

bool Espnow2MqttComponent::set_backup_key(const std::string &base64) {
  const auto key = e2m::parse_backup_key(base64);
  this->backup_key_error_.clear();
  if (!this->connection_->is_private()) {
    this->backup_key_error_ = "The connection to the bridge is not encrypted, so the backup key would not be safe";
  } else if (this->config_backup_key_ != nullptr) {
    this->backup_key_error_ = "The backup key is in the bridge's YAML, so change it there";
  } else if (!key) {
    this->backup_key_error_ = "The backup key must be 32 bytes in base64";
  } else if (!this->bridge_) {
    this->backup_key_error_ = "The bridge could not start. Its log says why";
  }
  if (!this->backup_key_error_.empty())
    return false;
  if (this->backup_key_ == *key)
    return true;
  esp_err_t err = nvs_set_blob(this->settings_, NVS_BACKUP_KEY, key->data(), key->size());
  if (err == ESP_OK)
    err = nvs_commit(this->settings_);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Can't save the backup key: %s", esp_err_to_name(err));
    this->backup_key_error_ = "The bridge can't write to its flash";
    return false;
  }
  this->backup_key_ = *key;
  this->carry_out_(this->bridge_->enable_backup(*key, this->keys_ != KEYS_OWN));
  return true;
}

// Each step is safe to stop after, because the bridge erases the devices at its next boot until the last one is done.
bool Espnow2MqttComponent::restore_(const e2m::Backup &backup) {
  const auto epoch = e2m::epoch_after_restore(backup.epoch, this->reserved_epoch_, random_uint32());
  esp_err_t err = epoch ? this->save_setting_(NVS_KEYS, this->keys_ = KEYS_RESTORING) : ESP_ERR_INVALID_STATE;
  if (err == ESP_OK)
    err = this->erase_devices_();
  if (err == ESP_OK)
    err = this->save_setting_(NVS_EPOCH, *epoch);
  for (const auto &device : backup.devices) {
    if (err != ESP_OK)
      break;
    const auto &key = device.key.bytes;
    err = nvs_set_blob(this->devices_, e2m::mac_text(device.mac).c_str(), key.data(), key.size());
  }
  if (err == ESP_OK)
    err = nvs_commit(this->devices_);
  if (err == ESP_OK)
    err = this->save_setting_(NVS_KEYS, KEYS_OWN);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Can't restore the backup: %s", esp_err_to_name(err));
    this->erase_devices_();
    return false;
  }
  ESP_LOGW(TAG, "Restored %zu devices from the backup, restarting", backup.devices.size());
  return true;
}

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
