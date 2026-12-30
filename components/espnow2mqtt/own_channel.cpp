#include "own_channel.h"

#if defined(USE_ESP32) && defined(USE_ESPNOW2MQTT_OWN_CHANNEL)

#include <esp_wifi.h>
#include <nvs.h>

#include <algorithm>
#include <iterator>
#include <utility>

#include "esphome/core/log.h"

namespace esphome::espnow2mqtt {

static const char *const TAG = "espnow2mqtt.channel";

static constexpr const char *NVS_SETTINGS = "espnow2mqtt";
static constexpr const char *NVS_CHANNEL = "channel";  // u32, from Home Assistant, or from the time on Wi-Fi

// Every country allows these, and the radio uses no others before somebody chooses one
static constexpr uint8_t EVERYWHERE = 11;

void OwnChannel::start() {
  nvs_handle_t settings;
  uint32_t channel = 0;
  bool is_new = true;
  if (nvs_open(NVS_SETTINGS, NVS_READONLY, &settings) == ESP_OK) {
    if (nvs_get_u32(settings, NVS_CHANNEL, &channel) == ESP_OK && channel >= 1 && channel <= e2m::kMaxChannel) {
      if (!this->tune_(channel))
        ESP_LOGE(TAG, "The radio can't use channel %u", static_cast<unsigned>(channel));
      is_new = false;
    }
    nvs_close(settings);
  }
  this->channel_ = this->parent_->get_wifi_channel();
  // The devices of a bridge are on its channel
  this->choose_ = this->choose_ && is_new && !this->bridge_->has_devices();
  if (this->choose_)
    this->scan_.start();
}

void OwnChannel::dump_config() { ESP_LOGCONFIG(TAG, "Channel: %u", this->channel_); }

std::string OwnChannel::set(uint8_t channel) {
  if (channel < 1 || channel > e2m::kMaxChannel)
    return "The channel must be from 1 to 13";
  this->end_scan_("The bridge has a new channel");
  if (!this->tune_(channel)) {
    this->tune_(this->channel_);
    return "The radio of this bridge can't use this channel";
  }
  nvs_handle_t settings;
  esp_err_t err = nvs_open(NVS_SETTINGS, NVS_READWRITE, &settings);
  if (err == ESP_OK) {
    err = nvs_set_u32(settings, NVS_CHANNEL, channel);
    if (err == ESP_OK)
      err = nvs_commit(settings);
    nvs_close(settings);
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Can't save the channel: %s", esp_err_to_name(err));
    this->tune_(this->channel_);
    return "The bridge can't write to its flash";
  }
  if (std::exchange(this->channel_, channel) != channel)
    this->bridge_->changed_channel();
  if (this->on_change_)
    this->on_change_();
  return "";
}

bool OwnChannel::tune_(uint8_t channel) {
  wifi_country_t country;
  if (channel > EVERYWHERE && esp_wifi_get_country(&country) == ESP_OK && country.nchan < e2m::kMaxChannel) {
    country.nchan = e2m::kMaxChannel;
    country.policy = WIFI_COUNTRY_POLICY_MANUAL;
    const esp_err_t err = esp_wifi_set_country(&country);
    if (err != ESP_OK)
      ESP_LOGE(TAG, "Can't allow the channels 12 and 13: %s", esp_err_to_name(err));
  }
  // ESPHome doesn't say if the radio refuses the channel
  this->parent_->set_channel_from_action(channel);
  return this->parent_->get_wifi_channel() == channel;
}

bool OwnChannel::scan(ScanDone done) {
  if (this->scan_done_)
    return false;
  this->scan_done_ = std::move(done);
  if (!this->scan_.is_running())
    this->scan_.start();
  return true;
}

std::vector<e2m::ChannelLoad> OwnChannel::loads() const {
  std::vector<uint8_t> channels(std::begin(e2m::kSeparateChannels), std::end(e2m::kSeparateChannels));
  if (std::find(channels.begin(), channels.end(), this->channel_) == channels.end())
    channels.push_back(this->channel_);
  std::vector<e2m::ChannelLoad> loads;
  for (const uint8_t channel : channels)
    loads.push_back(this->scan_.survey().load(channel));
  return loads;
}

void OwnChannel::loop() {
  this->step_();
  this->fast_loop_.set(this->scan_.is_running());
}

void OwnChannel::step_() {
  if (!this->scan_.is_running())
    return;
  if (this->scan_.is_away()) {
    if (this->scan_.come_back(this->channel_))
      this->bridge_->return_to_channel();
    return;
  }
  std::string busy = this->bridge_->why_stay_on_channel();
  if (this->why_stay_ && busy.empty())
    busy = this->why_stay_();
  if (!busy.empty()) {
    this->end_scan_(busy);
  } else if (!this->scan_.is_done()) {
    if (this->scan_.is_ready() && this->bridge_->leave_channel()) {
      this->scan_.leave();
      if (!this->scan_.is_away())
        this->bridge_->return_to_channel();
    }
  } else if (!this->scan_.worked()) {
    this->end_scan_("The bridge can't listen for Wi-Fi networks");
  } else {
    const bool choose = this->choose_ && !this->bridge_->has_devices();
    this->end_scan_("");
    if (choose) {
      const uint8_t channel = this->scan_.survey().quietest();
      ESP_LOGI(TAG, "Channel %u is the quietest one here", channel);
      this->set(channel);
    }
  }
}

void OwnChannel::end_scan_(const std::string &error) {
  if (!this->scan_.is_running())
    return;
  this->scan_.stop(this->channel_);
  this->bridge_->return_to_channel();
  this->choose_ = false;
  if (const ScanDone done = std::exchange(this->scan_done_, nullptr))
    done(error);
}

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32 && USE_ESPNOW2MQTT_OWN_CHANNEL
