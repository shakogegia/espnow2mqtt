#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "espnow2mqtt/description.h"
#include "espnow2mqtt/protocol.h"
#include "espnow2mqtt/report.h"

namespace e2m {

inline constexpr char kAvailabilityTopic[] = "espnow2mqtt/bridge/availability";

std::string mac_text(const Mac& mac);
std::string device_id(const Mac& device);
std::string bridge_id(const Mac& bridge);

std::string discovery_topic(const Mac& device);
std::string state_topic(const Mac& device);
std::string event_topic(const Mac& device, std::string_view key);
std::string command_topic(const Mac& device, std::string_view key);

// Home Assistant device-based discovery payload for one device.
std::string discovery_payload(const Mac& device, const Mac& bridge,
                              const Description& description);

struct Message {
  std::string topic;
  std::string payload;
};

inline bool operator==(const Message& a, const Message& b) {
  return a.topic == b.topic && a.payload == b.payload;
}

// The bridge's own device, which every device names in via_device.
Message bridge_discovery(const Mac& bridge);

// The device's discovery message. If `previous` has components that
// `description` lacks or has on another platform, a message that removes them
// from Home Assistant comes first. Publish both in this order.
std::vector<Message> device_discovery(const Mac& device, const Mac& bridge,
                                      const Description& description,
                                      const Description* previous = nullptr);

// The state message, if the report has state values, then one message per
// event. Fails when an item does not fit the description.
Result<std::vector<Message>> report_messages(const Mac& device, const Description& description,
                                             const Report& report);

}  // namespace e2m
