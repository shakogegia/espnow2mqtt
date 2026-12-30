#include "usb_connection.h"

#if defined(USE_ESP32) && defined(USE_ESPNOW2MQTT_USB)

#include <driver/uart.h>
#include <esp_wifi.h>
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

namespace esphome::espnow2mqtt {

static const char *const TAG = "espnow2mqtt.usb";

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
  this->channel_->set_why_stay([this]() -> std::string {
    return this->updater_ != nullptr && this->updater_->is_running() ? "The bridge is getting an update" : "";
  });
  this->channel_->set_on_change([this] { this->send_info_(); });
  this->channel_->start();
}

void UsbConnection::dump_config() { ESP_LOGCONFIG(TAG, "Connection: USB"); }

void UsbConnection::describe(e2m::BridgeHealth &health) const {
  health.channel = this->channel_->get();
  health.max_channel = e2m::kMaxChannel;
}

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
  this->write_();
  // Nothing wakes the main loop when bytes arrive, and a device waits for the next part of its firmware
  this->fast_loop_.set(this->link_.waiting() > 0 || this->bridge_->is_updating());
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
      this->channel_->forget_scan();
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
      this->answer_(request, this->channel_->set(fields.u8()));
      break;
    case e2m::UsbRequest::ScanChannels:
      this->scan_channels_(request);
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
    if (request == e2m::UsbRequest::StartUpdate)
      this->bridge_->begin_update();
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

void UsbConnection::scan_channels_(uint16_t request) {
  const bool starts = this->channel_->scan([this, request](const std::string &error) {
    if (error.empty()) {
      const auto loads = this->channel_->loads();
      e2m::Writer message(4 * loads.size());
      for (const e2m::ChannelLoad &load : loads) {
        message.u8(load.channel);
        message.u8(load.networks);
        message.u16(load.busy);
      }
      this->link_.send(e2m::UsbToComputer::Channels, message.written());
    }
    this->answer_(request, error);
  });
  if (!starts)
    this->answer_(request, "The bridge is listening already");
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
  info.channel = this->channel_->get();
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
