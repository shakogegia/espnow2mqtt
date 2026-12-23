#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "espnow2mqtt/description.h"
#include "espnow2mqtt/payloads.h"
#include "espnow2mqtt/protocol.h"
#include "espnow2mqtt/report.h"

namespace e2m {

inline constexpr char kAvailabilityTopic[] = "espnow2mqtt/bridge/availability";
inline constexpr char kBridgeStateTopic[] = "espnow2mqtt/bridge/state";
inline constexpr char kPermitJoinTopic[] = "espnow2mqtt/bridge/set/permit_join";
inline constexpr char kPairingCodeTopic[] = "espnow2mqtt/bridge/set/pairing_code";
inline constexpr char kBackupTopic[] = "espnow2mqtt/bridge/backup";  // encrypted
inline constexpr char kOldBackupTopic[] = "espnow2mqtt/bridge/backup_old";

// The Forget button that the library adds to every device.
inline constexpr char kForgetKey[] = "e2m_forget";
// The firmware of a device that takes updates.
inline constexpr char kUpdateKey[] = "e2m_update";

std::string mac_text(const Mac& mac);
std::string device_id(const Mac& device);
std::string bridge_id(const Mac& bridge);

std::string discovery_topic(const Mac& device);
std::string bridge_discovery_topic(const Mac& bridge);
std::string state_topic(const Mac& device, std::string_view key);
std::string event_topic(const Mac& device, std::string_view key);
std::string command_topic(const Mac& device, std::string_view key);

struct CommandTarget {
  Mac device;
  std::string_view key;
};

// The reverse of command_topic(). nullopt for any other topic.
std::optional<CommandTarget> parse_command_topic(std::string_view topic);

// Home Assistant device-based discovery payload for one device.
std::string discovery_payload(const Mac& device, const Mac& bridge,
                              const Description& description);

struct Message {
  std::string topic;
  std::string payload;
  bool retain = false;  // only report_messages() sets it
};

inline bool operator==(const Message& a, const Message& b) {
  return a.topic == b.topic && a.payload == b.payload;
}

// The bridge's own device, which every device names in via_device.
// The Home Assistant states that a device asks for, for the integration that
// publishes them. An empty list deletes the retained message.
Message watch_message(const Mac& device, const std::vector<std::string>& paths);

Message bridge_discovery(const Mac& bridge);

// The device's discovery message, with the entities that the library adds. If
// `previous` has components that `description` lacks or has on another
// platform, a message that removes them from Home Assistant comes first.
// Publish both in this order.
std::vector<Message> device_discovery(const Mac& device, const Mac& bridge,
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

// Reads what Home Assistant sent for a control. Fails with BadValue when the
// text does not fit the entity.
Result<Value> parse_command(const Entity& entity, std::string_view payload);

// data becomes a JSON string, not JSON, so a device can't change the message
// around it. Home Assistant parses it.
Message call_message(const Mac& device, const Call& call);

struct UpdateStatus {
  std::string installed;
  std::string latest;  // the same if there is nothing newer
  bool in_progress = false;
  std::optional<unsigned> percent{};  // once the device fetches it
  std::string note{};                 // for people, why the last try failed
};

Message update_message(const Mac& device, const UpdateStatus& status);
std::string update_topic(const Mac& device);

Message diagnostics_message(const Mac& device, int rssi, unsigned loss_percent);

// The text is for people. Programs read the other fields.
struct LastPairing {
  std::string text = "None since the bridge started";
  const char* result = "none";  // none, paired, refused, timeout or cancelled
  std::string device = "";      // its MAC address, if one is involved
  const char* error = "";       // error_name of a refusal or of a bad description
};

struct BridgeStatus {
  bool permit_join = false;
  bool has_code = false;  // the code itself never leaves the bridge
  LastPairing last_pairing;
  std::string backup = "Off";
};

Message bridge_state_message(const BridgeStatus& status);

}  // namespace e2m
