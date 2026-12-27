#include "computer.h"

#include <utility>

using namespace e2m;

static Bytes bytes_of(const std::string &text) { return {text.begin(), text.end()}; }
static std::string text_of(ByteView bytes) { return {bytes.begin(), bytes.end()}; }

static std::string field(const std::string &json, const std::string &name) {
  const std::string start = "\"" + name + "\":\"";
  const size_t at = json.find(start);
  if (at == std::string::npos)
    return "";
  return json.substr(at + start.size(), json.find('"', at + start.size()) - at - start.size());
}

void Computer::run() {
  if (!chip.cable) {
    this->hang_up();
    chip.usb_to_bridge.clear();
    chip.usb_to_computer.clear();
    return;
  }
  const Bytes arrived(chip.usb_to_computer.begin(), chip.usb_to_computer.end());
  chip.usb_to_computer.clear();
  this->end_.take(arrived, chip.now);

  while (this->end_.received.size() >= 4) {
    Reader message(this->end_.received);
    const size_t size = message.u32();
    if (this->end_.received.size() < 4 + size)
      break;
    const uint8_t type = message.u8();
    const Bytes body(this->end_.received.begin() + 5, this->end_.received.begin() + 4 + size);
    this->end_.received.erase(this->end_.received.begin(), this->end_.received.begin() + 4 + size);
    this->handle_(type, body);
  }

  if (this->end_.closed || (this->end_.stream && this->end_.stream->is_silent(chip.now)))
    this->hang_up();
  if (!this->end_.stream) {
    if (chip.now - this->asked_at_ < 100)
      return;
    this->asked_at_ = chip.now;
    const Bytes question = check::Computer::open(this->session_);
    chip.usb_to_bridge.insert(chip.usb_to_bridge.end(), question.begin(), question.end());
    return;
  }

  if (this->works_ && this->connected_ != chip.broker_up) {
    if (chip.broker_up) {
      this->connected_ = true;
      for (const Chip::Message &message : std::exchange(this->late_, {}))
        broker_publish(message);
      if (this->takes_filters) {
        this->send_(UsbToBridge::Connected, {++this->count_, kUsbTakesFilters});
      } else {
        this->send_(UsbToBridge::Connected, {++this->count_});
      }
    } else {
      this->disconnect_();
      this->send_(UsbToBridge::Disconnected, {});
    }
  }
  while (this->ready_ && !chip.to_client.empty()) {
    const Chip::Message &message = chip.to_client.front();
    Writer body(2 + message.topic.size() + message.payload.size());
    body.u16(message.topic.size());
    body.bytes(bytes_of(message.topic));
    body.bytes(bytes_of(message.payload));
    this->send_(UsbToBridge::Message, *std::move(body).finish());
    chip.to_client.pop_front();
  }
  for (Bytes frame = this->end_.next(chip.now); !frame.empty(); frame = this->end_.next(chip.now))
    chip.usb_to_bridge.insert(chip.usb_to_bridge.end(), frame.begin(), frame.end());
}

uint16_t Computer::ask(UsbRequest request, const Bytes &values) {
  Writer body(3 + values.size());
  body.u16(++this->requests_);
  body.u8(static_cast<uint8_t>(request));
  body.bytes(values);
  this->send_(UsbToBridge::Request, *std::move(body).finish());
  return this->requests_;
}

void Computer::hang_up() {
  this->disconnect_();
  this->end_ = {};
  this->works_ = false;
  this->session_++;
}

void Computer::disconnect_() {
  if (this->ready_ && !this->quiet)
    chip.retained[this->availability_] = "offline";
  this->connected_ = this->ready_ = false;
  chip.client_topics.clear();
  chip.to_client.clear();
}

void Computer::send_(UsbToBridge type, const Bytes &body) { this->end_.send(static_cast<uint8_t>(type), body); }

void Computer::handle_(uint8_t type, ByteView body) {
  Reader fields(body);
  switch (static_cast<UsbToComputer>(type)) {
    case UsbToComputer::Info:
      this->info = text_of(body);
      this->infos++;
      this->availability_ = field(this->info, "availability_topic");
      this->works_ = this->info.find("\"works\":true") != std::string::npos;
      this->quiet = false;
      break;
    case UsbToComputer::Ready:
      this->ready_ = this->connected_ && fields.u8() == this->count_;
      if (this->ready_)
        broker_publish({this->availability_, "online", 0, true});
      break;
    case UsbToComputer::Publish: {
      const bool retain = fields.u8() != 0;
      const size_t size = fields.u16();
      const ByteView rest = fields.rest();
      const Chip::Message publish = {text_of(rest.first(size)), text_of(rest.skip(size)), 0, retain};
      if (this->ready_) {
        broker_publish(publish);
      } else if (retain) {
        // It was on its way when the broker went. The bridge won't repeat it.
        this->late_.push_back(publish);
      }
      break;
    }
    case UsbToComputer::Subscribe:
      if (this->ready_) {
        CHECK(this->takes_filters || text_of(body).find('+') == std::string::npos);
        chip.double_subscriptions += chip.client_topics.count(text_of(body));
        broker_subscribe(text_of(body));
      }
      break;
    case UsbToComputer::Unsubscribe:
      if (this->ready_)
        chip.client_topics.erase(text_of(body));
      break;
    case UsbToComputer::Answer: {
      const uint16_t request = fields.u16();
      this->answers[request] = text_of(fields.rest());
      break;
    }
    case UsbToComputer::Channels:
      this->channels.assign(body.begin(), body.end());
      break;
    case UsbToComputer::Quiet:
      this->quiet = true;
      break;
  }
}
