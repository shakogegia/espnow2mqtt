// The computer at the other end of the USB cable, between the bridge and the simulated broker. The real one is in
// custom_components/espnow2mqtt.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "../host/usb_computer.h"
#include "platform.h"

class Computer {
 public:
  // One millisecond
  void run();

  // Returns the number that the answer will have
  uint16_t ask(e2m::UsbRequest request, const e2m::Bytes &values);

  bool is_open() const { return this->end_.stream.has_value(); }
  void hang_up();  // without a word

  std::string info;                         // the last one
  std::map<uint16_t, std::string> answers;  // to the requests
  size_t infos{0};
  e2m::Bytes channels;  // how busy they are
  bool quiet{false};
  bool takes_filters{true};  // an older integration refuses them

 private:
  void send_(e2m::UsbToBridge type, const e2m::Bytes &body);
  void handle_(uint8_t type, e2m::ByteView body);
  void disconnect_();

  check::Computer end_;
  uint32_t session_{1};
  uint64_t asked_at_{0};
  std::string availability_;
  bool works_{false};
  bool connected_{false};
  bool ready_{false};
  std::vector<Chip::Message> late_;
  uint8_t count_{0};
  uint16_t requests_{0};
};
