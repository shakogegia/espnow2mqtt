#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "espnow2mqtt/description.h"
#include "espnow2mqtt/ownership.h"
#include "espnow2mqtt/payloads.h"
#include "espnow2mqtt/protocol.h"
#include "espnow2mqtt/report.h"

namespace e2m {

constexpr size_t kMaxDevices = 64;  // of one bridge

// The Forget button that the library adds to every device.
inline constexpr char kForgetKey[] = "e2m_forget";
// The firmware of a device that takes updates.
inline constexpr char kUpdateKey[] = "e2m_update";
inline constexpr char kPlaceKey[] = "e2m_place";
inline constexpr char kMoveKey[] = "e2m_move";

std::string mac_text(const Mac& mac);
std::string device_id(const Mac& device);
std::string bridge_id(const Mac& bridge);

std::string discovery_topic(const Mac& device);
std::string bridge_discovery_topic(const Mac& bridge);
std::string state_topic(const Mac& device, std::string_view key);
std::string event_topic(const Mac& device, std::string_view key);
std::string image_topic(const Mac& device, std::string_view key);
std::string command_topic(const Mac& device, std::string_view key);

struct CommandTarget {
  Mac device;
  std::string_view key;
};

// The reverse of command_topic(). nullopt for any other topic.
std::optional<CommandTarget> parse_command_topic(std::string_view topic);

// Home Assistant device-based discovery payload for one device.
std::string discovery_payload(const Mac& device, const BridgeId& bridge,
                              const Description& description);

struct Message {
  std::string topic;
  std::string payload;
  // Only report_messages() sets these.
  bool retain = false;
  bool is_value = false;  // the newest one replaces those before it
};

inline bool operator==(const Message& a, const Message& b) {
  return a.topic == b.topic && a.payload == b.payload;
}

// The bridge's own device, which every device names in via_device.
// The Home Assistant states that a device asks for, for the integration that
// publishes them. An empty list deletes the retained message.
Message watch_message(const Mac& device, const std::vector<std::string>& paths);

// The actions of a device with the names and types of their values, such as
// {"show":{"line":"string","seconds":"int"}}, for whatever wants to offer them. Home Assistant
// has no entity for an Action. An empty payload clears the topic of a device without one.
Message actions_message(const Mac& device, const Description& description);

Message bridge_discovery(const BridgeId& bridge, bool has_led = false, bool has_temperature = false);

// The device's discovery message, with the entities that the library adds. If
// `previous` has components that `description` lacks or has on another
// platform, a message that removes them from Home Assistant comes first.
// Publish both in this order.
std::vector<Message> device_discovery(const Mac& device, const BridgeId& bridge,
                                      const Description& description,
                                      const Description* previous = nullptr);

// One message per state value, then one per event. Each state has its own topic,
// because a report rarely has all of them. Fails when an item does not fit the
// description.
//
// A value that never expires is retained, so that it survives a restart of Home
// Assistant. One that expires is not: Home Assistant would start its time again.
Result<std::vector<Message>> report_messages(const Mac& device, const Description& description,
                                             const Report& report);

// Empty messages that remove the retained values of `previous` from the broker,
// except those that `next` still has. Publish them retained.
std::vector<Message> state_removals(const Mac& device, const Description& previous,
                                    const Description* next = nullptr);

// The topics on which Home Assistant sets this device's controls, and the
// one of its Forget button.
std::vector<std::string> command_topics(const Mac& device, const Description& description);
// One subscription for all of them.
std::string command_filter(const Mac& device);

// Reads what Home Assistant sent for a control. Fails with BadValue when the
// text does not fit the entity.
Result<Value> parse_command(const Entity& entity, std::string_view payload);

// data becomes a JSON string, not JSON, so a device can't change the message
// around it. Home Assistant parses it.
Message call_message(const Mac& device, const Call& call);

// The packet of a device without the entity id, for the integration.
Result<Message> picture_message(const Mac& device, const Description& description, const Piece& piece);

struct UpdateStatus {
  std::string product;
  std::string installed;
  std::string latest;  // the same if there is nothing newer
  bool in_progress = false;
  std::optional<unsigned> percent{};  // once the device fetches it
  std::string note{};                 // for people, why the last try failed
  bool risky = false;                 // the device can't go back to its old firmware
};

Message update_message(const Mac& device, const UpdateStatus& status);
std::string update_topic(const Mac& device);
Message download_message(const Mac& device, const DownloadReport& report,
                         const Delivery& delivery);

// How the packets of a device reach the bridge.
struct Route {
  std::string name = "Bridge";  // of the relay, for people
  std::optional<Mac> relay{};   // none if the device reaches the bridge itself
  std::optional<int> relay_rssi{};  // how well the relay, or the first of two, hears the device
  std::optional<Mac> first_relay{};  // of two, if the last one said it
  unsigned relays = 1;              // how many the packet passed, if there is one. Not authenticated
  bool is_relay = false;            // the device passes on the packets of others itself
  bool long_range = false;         // directly, in Espressif's Long Range mode
  bool choice_failed = false;       // somebody chose another way, and that doesn't work now
};

// Why the bridge refused the description of a device, for a person.
const char* description_problem(Error error);

// What a device on a battery does on average, as far as the bridge knows, and all that it did
// since it got power. From that, somebody with more memory can take the average over days.
struct Wake {
  std::optional<uint32_t> awake_ms{};
  std::optional<uint32_t> every_s{};
  std::optional<Wakes> total{};
};

// The loss is nullopt while the bridge has heard too little to say. awake says that the
// device never sleeps, as far as the bridge knows.
// start is why the device has just started. It is in one message only, like an event.
Message diagnostics_message(const Mac& device, int rssi, std::optional<unsigned> loss_percent,
                            const Route& route, bool awake, const Wake& wake = {},
                            StartReason start = StartReason::None,
                            std::optional<Error> cant_show = {});

// As the diagnostics message and the entity "Start" name it. nullptr for None.
const char* start_name(StartReason start);

// A line of the device's log, for whoever listens at that moment. Nobody keeps it. What is
// not UTF-8 or can't be printed is left out of the text.
Message log_message(const Mac& device, const LogLine& line);

// For somebody who looks for a good place for the device: its latest diagnostics message, and how
// many of the last questions it answered. per_second is how often the bridge asks at most. It could
// ask kPlaceFastest times, which older bridges don't say.
// With is_chosen, somebody tries a way: radio is a relay, the device itself, or nullopt for any.
constexpr uint8_t kPlaceFastest = 4;
Message place_message(const Mac& device, const std::optional<Message>& diagnostics, size_t asked,
                      size_t answers, unsigned per_second, bool is_chosen,
                      const std::optional<Mac>& radio);

// The text is for people. Programs read the other fields.
struct LastPairing {
  std::string text = "None since the bridge started";
  const char* result = "none";  // none, paired, refused, timeout or cancelled
  std::string device = "";      // its MAC address, if one is involved
  const char* error = "";       // error_name of a refusal or of a bad description
};

// An LED on the bridge's board that Home Assistant can switch.
struct BridgeLed {
  bool on = false;
  std::optional<uint8_t> pin{};  // if Home Assistant has set it, and not the bridge's YAML
  bool inverted = false;
  bool color = false;  // it takes its color as data
};

// The pins that choose the antenna of the bridge's board, by the level that they need.
struct BridgeAntenna {
  std::vector<uint8_t> low, high;

  bool operator==(const BridgeAntenna& other) const { return low == other.low && high == other.high; }
  bool operator!=(const BridgeAntenna& other) const { return !(*this == other); }
};

struct BridgeStatus {
  bool permit_join = false;
  bool has_code = false;  // the code itself never leaves the bridge
  LastPairing last_pairing;
  std::string backup = "Off";
  const char* backup_state = "off";  // off, none, on, unreadable or failed
  std::optional<BridgeLed> led{};    // none if the bridge has no LED to switch
  BridgeAntenna antenna{};           // empty unless Home Assistant has set it
};

Message bridge_state_message(const BridgeId& bridge, const BridgeStatus& status);

struct BridgeHealth {
  uint32_t uptime_s = 0;
  uint32_t boots = 0;
  std::optional<int> wifi_rssi;  // not for a bridge on a USB cable
  int channel = 0;
  uint32_t free_heap = 0;
  size_t devices = 0;
  std::optional<int> temperature{};  // of the chip in °C, if it has a sensor
  bool low_power = false;            // of the radio, so the range is shorter
  std::optional<bool> long_range{};  // if it hears that mode, none if the radio can't
  std::optional<int> max_channel{};  // the highest that somebody can choose, none if a router chooses
};

// What a bridge on a USB cable tells the computer first.
struct UsbInfo {
  std::string version;  // of the firmware, if it has one
  std::string chip;
  int channel = 0;
  bool works = true;    // if not, its log says why
  std::string manifest; // where its updates are, if the computer can install them
};

std::string usb_info(const BridgeId& bridge, const UsbInfo& info);

Message health_message(const BridgeId& bridge, const BridgeHealth& health);

}  // namespace e2m
