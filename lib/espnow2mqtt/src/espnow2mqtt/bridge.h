#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include "espnow2mqtt/description.h"
#include "espnow2mqtt/discovery.h"
#include "espnow2mqtt/error.h"
#include "espnow2mqtt/payloads.h"
#include "espnow2mqtt/protocol.h"
#include "espnow2mqtt/replay.h"

namespace e2m {

// A description larger than this is refused, so one device can't fill the
// bridge's memory.
constexpr size_t kMaxStoredDescription = 2048;

// What the bridge keeps about a device across a reboot.
struct SavedDevice {
  std::optional<Seq> last_seq;
  Bytes description;  // encoded, empty if the device has not described itself
};

// What the caller must do after a frame was accepted.
struct Received {
  Mac device;
  std::vector<Message> discovery;  // publish retained, before messages
  std::vector<Message> messages;   // publish, not retained
  Bytes reply;                     // send to the MAC address the frame came from
  bool description_changed = false;
};

// The bridge's protocol logic, without radio, MQTT or flash. Build A runs it
// inside ESPHome, build B on the USB dongle.
class Bridge {
 public:
  // epoch must be higher than at any earlier boot and already saved to flash:
  // the bridge's nonces repeat otherwise.
  Bridge(const Mac& own, uint32_t epoch) : own_(own), seq_(Seq{epoch, 0}) {}

  // A saved description that no longer decodes is dropped, and the device is
  // asked to describe itself again.
  void add_device(const Mac& mac, const Key& key, const SavedDevice& saved);

  Result<Received> receive(ByteView frame);

  // Every retained discovery message, the bridge's own device first.
  std::vector<Message> discovery() const;

  // The state to save for a known device.
  std::optional<SavedDevice> saved(const Mac& mac) const;

 private:
  struct StoredDescription {
    Bytes encoded;
    uint16_t hash;
    Description description;
  };

  struct Device {
    Key key;
    ReplayGuard replay;
    std::optional<Error> refused;  // why the packet at replay.last() got no Ack
    std::optional<StoredDescription> stored;
    DescribeAssembler assembler{kMaxStoredDescription};
  };

  Result<Received> describe(Device& device, const Packet& packet) const;
  static Result<Received> report(const Device& device, const Packet& packet);
  Result<Received> acknowledge(const Device& device, const Header& header, Received received);

  // A report that was built on another description can't be used.
  static bool unusable(const Device& device, const Header& header);

  Mac own_;
  SeqCounter seq_;
  std::map<Mac, Device> devices_;
};

}  // namespace e2m
