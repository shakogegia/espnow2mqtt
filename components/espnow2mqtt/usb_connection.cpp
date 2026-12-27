#include "usb_connection.h"

#if defined(USE_ESP32) && defined(USE_ESPNOW2MQTT_USB)

#include <driver/uart.h>
#include <esp_wifi.h>
#include <nvs.h>
#ifdef USE_LOGGER_UART_SELECTION_USB_SERIAL_JTAG
#include <driver/usb_serial_jtag.h>
#endif
#if defined(USE_LOGGER_UART_SELECTION_USB_CDC) && defined(CONFIG_ESP_CONSOLE_USB_CDC)  // not on every chip
#include <esp_private/usb_console.h>
#endif

#include <algorithm>
#include <utility>

#include "esphome/components/logger/logger.h"
#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include "power_choice.h"

namespace esphome::espnow2mqtt {

static const char *const TAG = "espnow2mqtt.usb";

static constexpr const char *NVS_SETTINGS = "espnow2mqtt";
static constexpr const char *NVS_CHANNEL = "channel";  // u32, from Home Assistant, or from the time on Wi-Fi

static constexpr const char *NVS_POWER = "wifi_power";  // u8, a Power, from the time on Wi-Fi

// Every country allows these
static constexpr uint8_t MAX_CHANNEL = 11;

// A message waits in the queue of the bridge above this, where it can still expire
static constexpr size_t MAX_WAITING = 2 * 1024;

// How long to wait after a write that failed
static constexpr uint32_t BLOCKED_MS = 100;
static constexpr uint32_t GOODBYE_TIMEOUT_MS = 1000;
static constexpr uint32_t BITS_PER_BYTE = 10;  // on a serial line

#if defined(USE_LOGGER_UART_SELECTION_USB_CDC) || defined(USE_LOGGER_UART_SELECTION_USB_SERIAL_JTAG)
static constexpr bool IS_SERIAL = false;
#else
static constexpr bool IS_SERIAL = true;
#endif

static constexpr uint8_t NO_LED = 255;

static constexpr const char *TOO_OLD = "The bridge's firmware is too old for this";

static e2m::ByteView view(const std::string &text) {
  return {reinterpret_cast<const uint8_t *>(text.data()), text.size()};
}

static std::string text(e2m::ByteView bytes) { return {bytes.begin(), bytes.end()}; }

void UsbConnection::start(ConnectionListener *listener) {
  this->listener_ = listener;
  nvs_handle_t settings;
  uint32_t channel = 0;
  bool is_new = true;
  if (nvs_open(NVS_SETTINGS, NVS_READONLY, &settings) == ESP_OK) {
    if (nvs_get_u32(settings, NVS_CHANNEL, &channel) == ESP_OK && channel >= 1 && channel <= MAX_CHANNEL) {
      this->parent_->set_channel_from_action(channel);
      is_new = false;
    }
    uint8_t power;
    // A board that garbles what it sends at full power does so without Wi-Fi too
    if (nvs_get_u8(settings, NVS_POWER, &power) == ESP_OK && power == static_cast<uint8_t>(Power::LOW))
      this->low_power_ = esp_wifi_set_max_tx_power(LOW_POWER) == ESP_OK;
    nvs_close(settings);
  }
  this->channel_ = this->parent_->get_wifi_channel();
  // The devices of a bridge are on its channel
  this->choose_channel_ = this->choose_channel_ && is_new && !this->bridge_->has_devices();
  if (this->choose_channel_)
    this->channels_.start();
}

void UsbConnection::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Connection: USB\n"
                "  Channel: %u\n"
                "  Transmit power: %s",
                this->channel_, this->low_power_ ? "low" : "full");
}

void UsbConnection::describe(e2m::BridgeHealth &health) const { health.channel = this->channel_; }

// The port

// Logger::console_read() takes a single byte, which costs as much as taking all. For a part of a firmware, that adds up
// to more than 5 ms, in which the bridge can't send anything.
static size_t read_port(uint8_t *bytes, size_t size) {
#if defined(USE_LOGGER_UART_SELECTION_USB_CDC)
#ifdef CONFIG_ESP_CONSOLE_USB_CDC
  const auto taken = esp_usb_console_available_for_read() > 0
                         ? esp_usb_console_read_buf(reinterpret_cast<char *>(bytes), size)
                         : 0;
#else
  const int taken = 0;
#endif
#elif defined(USE_LOGGER_UART_SELECTION_USB_SERIAL_JTAG)
  const int taken = usb_serial_jtag_read_bytes(bytes, size, 0);
#else
  const int taken = uart_read_bytes(logger::global_logger->get_uart_num(), bytes, size, 0);
#endif
  return taken > 0 ? taken : 0;
}

void UsbConnection::loop() {
  this->read_();
  for (const auto &event : this->link_.tick(millis_64()))
    this->handle_(event);
  if (this->led_request_ && this->bridge_->led_done())
    this->answer_(*std::exchange(this->led_request_, std::nullopt), this->bridge_->led_error());
  this->scan_();
  this->write_();
  // Nothing wakes the main loop when bytes arrive, and a device waits for the next part of its firmware
  this->fast_loop_.set(this->link_.waiting() > 0 || this->channels_.is_running() || this->bridge_->is_updating());
}

void UsbConnection::read_() {
  uint8_t bytes[256];
  while (const size_t size = read_port(bytes, sizeof bytes)) {
    for (const auto &event : this->link_.receive({bytes, size}, millis_64()))
      this->handle_(event);
  }
}

void UsbConnection::write_() {
  if (millis_64() < this->write_at_)
    return;
  auto *port = logger::global_logger;
  while (true) {
    if (this->unwritten_.empty())
      this->unwritten_ = this->link_.next_frame(millis_64());
    const size_t size = this->unwritten_.size();
    if (size == 0)
      return;
    const size_t written = port->console_write(this->unwritten_.data(), size);
    this->unwritten_.erase(this->unwritten_.begin(), this->unwritten_.begin() + written);
    if (written < size) {
      // Nobody reads, or not that fast. Each try can stop the main loop for 20 ms.
      if (!this->link_.is_open())
        this->unwritten_.clear();
      this->write_at_ = millis_64() + (written == 0 ? BLOCKED_MS : 0);
      return;
    }
    if (IS_SERIAL) {
      // Another frame would have to wait for this one, and the main loop with it
      this->write_at_ = millis_64() + size * BITS_PER_BYTE * 1000 / port->get_baud_rate();
      return;
    }
  }
}

void UsbConnection::on_safe_shutdown() {
  if (!this->link_.is_open())
    return;
  const uint32_t start = millis();
  const auto has_time = [start] { return millis() - start < GOODBYE_TIMEOUT_MS; };
  while (this->link_.waiting() > 0 && has_time()) {
    uint8_t bytes[64];
    while (const size_t size = read_port(bytes, sizeof bytes))
      this->link_.receive({bytes, size}, millis_64());  // only for its confirmations
    this->write_();
    delay(1);
  }
  this->link_.close();
  // The goodbye takes a few milliseconds. Without it, the computer notices after the restart.
  for (int i = 0; i < 50; i++) {
    this->write_();
    delay(1);
  }
}

// What comes from the computer

void UsbConnection::handle_(const e2m::UsbLink::Event &event) {
  switch (event.kind) {
    case e2m::UsbLink::Event::Kind::Opened:
      ESP_LOGI(TAG, "The computer is there");
      this->send_info_();
      break;
    case e2m::UsbLink::Event::Kind::Closed:
      ESP_LOGW(TAG, "The computer is gone");
      this->led_request_.reset();
      this->scan_request_.reset();
      if (this->updater_ != nullptr)
        this->updater_->stop();
      this->stay_();
      this->disconnect_();
      break;
    case e2m::UsbLink::Event::Kind::Message:
      this->handle_message_(event.message);
      break;
  }
}

void UsbConnection::handle_message_(const e2m::UsbMessage &message) {
  e2m::Reader fields(message.body);
  switch (static_cast<e2m::UsbToBridge>(message.type)) {
    case e2m::UsbToBridge::Connected: {
      if (!this->works_ || this->listener_ == nullptr)
        return;
      this->disconnect_();
      const uint8_t count = fields.u8();
      this->takes_filters_ = fields.u8() & e2m::kUsbTakesFilters;  // 0 if it isn't there
      this->link_.send(e2m::UsbToComputer::Ready, {&count, 1});
      this->connected_ = true;
      for (const std::string &topic : this->topics_)
        this->send_(e2m::UsbToComputer::Subscribe, topic);
      this->listener_->on_mqtt_connect();
      break;
    }
    case e2m::UsbToBridge::Disconnected:
      this->disconnect_();
      break;
    case e2m::UsbToBridge::Message: {
      const size_t size = fields.u16();
      const e2m::ByteView rest = fields.rest();
      if (!this->connected_ || fields.failed() || rest.size() < size)
        return;
      const std::string topic = text(rest.first(size)), payload = text(rest.skip(size));
      this->listener_->on_mqtt_message({topic.c_str(), topic.size()}, {payload.c_str(), payload.size()});
      break;
    }
    case e2m::UsbToBridge::Request:
      this->handle_request_(fields);
      break;
  }
}

void UsbConnection::disconnect_() {
  if (std::exchange(this->connected_, false))
    this->listener_->on_mqtt_disconnect();
}

void UsbConnection::handle_request_(e2m::Reader &fields) {
  const uint16_t request = fields.u16();
  const auto kind = static_cast<e2m::UsbRequest>(fields.u8());
  switch (kind) {
    case e2m::UsbRequest::SetBackupKey:
      this->bridge_->set_backup_key(text(fields.rest()));
      this->answer_(request, this->bridge_->backup_key_error());
      break;
    case e2m::UsbRequest::SetName:
      this->bridge_->rename(text(fields.rest()));
      this->answer_(request, this->bridge_->rename_error());
      break;
    case e2m::UsbRequest::SetLed: {
      const uint8_t pin = fields.u8();
      this->bridge_->set_led(pin == NO_LED ? -1 : pin, fields.u8() != 0);
      this->led_request_ = request;
      break;
    }
    case e2m::UsbRequest::SetColorLed:
      this->bridge_->set_color_led(fields.u8());
      this->led_request_ = request;
      break;
    case e2m::UsbRequest::SetAntenna: {
      const size_t low = fields.u8();
      const e2m::ByteView pins = fields.rest();
      this->bridge_->set_antenna(pins.first(low), pins.skip(low));
      this->answer_(request, this->bridge_->antenna_error());
      break;
    }
    case e2m::UsbRequest::SetChannel:
      this->answer_(request, this->set_channel_(fields.u8()));
      break;
    case e2m::UsbRequest::ScanChannels:
      if (this->scan_request_) {
        this->answer_(request, "The bridge is listening already");
        break;
      }
      this->scan_request_ = request;
      if (!this->channels_.is_running())
        this->channels_.start();
      break;
    case e2m::UsbRequest::LeaveUsb:
      if (this->updater_ == nullptr) {
        this->answer_(request, TOO_OLD);
        break;
      }
      this->is_leaving_ = this->bridge_->prepare_switch();
      this->answer_(request, this->bridge_->switch_error());
      break;
    case e2m::UsbRequest::StartUpdate:
    case e2m::UsbRequest::WriteUpdate:
    case e2m::UsbRequest::FinishUpdate:
      this->answer_(request, this->updater_ == nullptr ? TOO_OLD : this->update_(kind, fields));
      break;
    default:
      this->answer_(request, TOO_OLD);
  }
}

std::string UsbConnection::update_(e2m::UsbRequest request, e2m::Reader &fields) {
  std::string error;
  if (request == e2m::UsbRequest::FinishUpdate) {
    error = this->updater_->finish();
    if (error.empty())
      this->is_leaving_ = false;  // it has left, and the way back has to outlive the end of the session
  } else {
    const uint32_t number = fields.u32();
    error = request == e2m::UsbRequest::StartUpdate ? this->updater_->start(number, text(fields.rest()))
                                                    : this->updater_->write(number, fields.rest());
  }
  if (!error.empty())
    this->stay_();
  return error;
}

void UsbConnection::stay_() {
  if (std::exchange(this->is_leaving_, false))
    this->bridge_->cancel_switch();
}

std::string UsbConnection::set_channel_(uint8_t channel) {
  if (channel < 1 || channel > MAX_CHANNEL)
    return "The channel must be from 1 to 11";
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
    return "The bridge can't write to its flash";
  }
  this->end_scan_("The bridge has a new channel");
  this->parent_->set_channel_from_action(channel);
  if (std::exchange(this->channel_, channel) != channel)
    this->bridge_->changed_channel();
  this->send_info_();
  return "";
}

// The search for a quiet channel

void UsbConnection::scan_() {
  if (!this->channels_.is_running())
    return;
  if (this->channels_.is_away()) {
    if (this->channels_.come_back(this->channel_))
      this->bridge_->return_to_channel();
    return;
  }
  std::string busy = this->bridge_->why_stay_on_channel();
  if (this->updater_ != nullptr && this->updater_->is_running())
    busy = "The bridge is getting an update";
  if (!busy.empty()) {
    this->end_scan_(busy);
  } else if (!this->channels_.is_done()) {
    if (this->channels_.is_ready() && this->bridge_->leave_channel()) {
      this->channels_.leave();
      if (!this->channels_.is_away())
        this->bridge_->return_to_channel();
    }
  } else if (!this->channels_.worked()) {
    this->end_scan_("The bridge can't listen for Wi-Fi networks");
  } else {
    if (this->scan_request_)
      this->send_channels_();
    const bool choose = this->choose_channel_ && !this->bridge_->has_devices();
    this->end_scan_("");
    if (choose) {
      const uint8_t channel = this->channels_.survey().quietest();
      ESP_LOGI(TAG, "Channel %u is the quietest one here", channel);
      this->set_channel_(channel);
    }
  }
}

void UsbConnection::end_scan_(const std::string &error) {
  if (!this->channels_.is_running())
    return;
  this->channels_.stop(this->channel_);
  this->bridge_->return_to_channel();
  this->choose_channel_ = false;
  if (this->scan_request_)
    this->answer_(*std::exchange(this->scan_request_, std::nullopt), error);
}

void UsbConnection::send_channels_() {
  std::vector<uint8_t> channels(std::begin(e2m::kSeparateChannels), std::end(e2m::kSeparateChannels));
  if (std::find(channels.begin(), channels.end(), this->channel_) == channels.end())
    channels.push_back(this->channel_);
  e2m::Writer message(4 * channels.size());
  for (const uint8_t channel : channels) {
    const e2m::ChannelLoad load = this->channels_.survey().load(channel);
    message.u8(load.channel);
    message.u8(load.networks);
    message.u16(load.busy);
  }
  this->link_.send(e2m::UsbToComputer::Channels, message.written());
}

// What goes to the computer

void UsbConnection::send_(e2m::UsbToComputer type, const std::string &text) { this->link_.send(type, view(text)); }

void UsbConnection::send_info_() {
  uint8_t mac[6];
  esp_wifi_get_mac(WIFI_IF_STA, mac);
  e2m::UsbInfo info;
#ifdef ESPHOME_PROJECT_VERSION
  info.version = ESPHOME_PROJECT_VERSION;
#endif
  info.chip = ESPHOME_VARIANT;
  info.channel = this->channel_;
  info.works = this->works_;
  if (this->updater_ != nullptr)
    info.manifest = this->updater_->manifest();
  e2m::BridgeId id({}, this->name_->get());
  std::copy_n(mac, id.mac.size(), id.mac.begin());
  this->send_(e2m::UsbToComputer::Info, e2m::usb_info(id, info));
}

void UsbConnection::answer_(uint16_t request, const std::string &error) {
  e2m::Writer answer(2 + error.size());
  answer.u16(request);
  answer.bytes(view(error));
  this->link_.send(e2m::UsbToComputer::Answer, answer.written());
}

bool UsbConnection::publish(const std::string &topic, const std::string &payload, bool retain) {
  if (!this->connected_)
    return false;
  // An empty message is short and clears a topic, and the subscription that needs that comes next
  if (!payload.empty() && this->link_.waiting() >= MAX_WAITING)
    return false;
  e2m::Writer message(3 + topic.size() + payload.size());
  message.u8(retain ? 1 : 0);
  message.u16(topic.size());
  message.bytes(view(topic));
  message.bytes(view(payload));
  this->link_.send(e2m::UsbToComputer::Publish, message.written());
  return true;
}

void UsbConnection::subscribe(const std::string &topic) {
  this->topics_.push_back(topic);
  if (this->connected_)
    this->send_(e2m::UsbToComputer::Subscribe, topic);
}

void UsbConnection::unsubscribe(const std::string &topic) {
  std::erase(this->topics_, topic);
  if (this->connected_)
    this->send_(e2m::UsbToComputer::Unsubscribe, topic);
}

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32 && USE_ESPNOW2MQTT_USB
