#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// A bridge and a device, each from an old release or from the code as it is now. This
// file has no type of the library, because the old one has the same names for others.
namespace versions {

using Raw = std::vector<uint8_t>;

struct Message {
  std::string topic;
  std::string payload;
  bool retain = false;
};

// What a bridge keeps in its flash.
struct BridgeFlash {
  struct Device {
    Raw mac;
    Raw key;
    Raw description;
    Raw settings;
  };
  std::vector<Device> devices;
  std::string links;
  uint32_t epoch = 0;
  bool is_garage = false;  // the second bridge of a home
};

struct Output {
  std::vector<std::string> unsubscribe;
  std::vector<std::string> subscribe;
  std::vector<Message> publish;
  std::vector<Raw> send;
  bool restart = false;  // after it restored a backup
};

class BridgeSide {
 public:
  virtual ~BridgeSide() = default;
  virtual Output connect(uint64_t now) = 0;
  virtual Output tick(uint64_t now) = 0;
  virtual Output message(const Message& message, uint64_t now) = 0;
  virtual Output receive(const Raw& frame, uint64_t now) = 0;
};

// What a device keeps while it is off or in deep sleep.
struct DeviceMemory {
  Raw flash;
  Raw rtc;
};

struct DeviceWorld {
  uint64_t now = 0;
  std::vector<Raw> to_device;
  std::function<void(const Raw&)> to_bridge;
  std::vector<std::string> heard;     // the commands and states that the device got
  std::vector<std::string> problems;  // must stay empty
  Raw firmware;                       // the new one that the device wrote
  bool updated = false;               // it has all of it and restarts
};

struct DeviceStart {
  bool stays_awake = false;
  bool from_sleep = false;
  bool has_tag = false;  // a tag reader, which releases before 0.10.0 don't know
  std::string pairing_code;
  std::string update_key;  // whose firmware it takes, empty for none
};

class DeviceSide {
 public:
  virtual ~DeviceSide() = default;
  virtual void loop() = 0;
  virtual bool is_asleep() = 0;
  virtual void sleep() = 0;
  // Sets every entity to a value for this round, calls an action, and then sleeps.
  virtual void report(int round) = 0;
};

namespace old_release {
extern const bool kKnowsTags;
extern const bool kHasLinks;
extern const bool kHidesShortCodes;  // from an attacker, while a device pairs
std::unique_ptr<BridgeSide> make_bridge(BridgeFlash& flash, uint64_t now);
std::unique_ptr<DeviceSide> make_device(DeviceMemory& memory, DeviceWorld& world, DeviceStart start);
}  // namespace old_release

namespace this_code {
std::unique_ptr<BridgeSide> make_bridge(BridgeFlash& flash, uint64_t now);
std::unique_ptr<DeviceSide> make_device(DeviceMemory& memory, DeviceWorld& world, DeviceStart start);
}  // namespace this_code

}  // namespace versions
