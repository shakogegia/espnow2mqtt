#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "espnow2mqtt/description.h"
#include "espnow2mqtt/error.h"
#include "espnow2mqtt/protocol.h"
#include "espnow2mqtt/report.h"

namespace e2m {

// The user can let an entity of one device set a control of another one. The bridge does
// that by itself, so it works without Home Assistant.
struct ControlLink {
  Mac source{};
  uint64_t key_mark = 0;   // of the source, so that nothing else can pair under its address
  std::string trigger;     // the key of the entity
  std::string when;        // an event type, "on", "off", "above 60 57" or "below 18 19"
  Mac target{};
  std::string control;  // the key of the entity
  // As in MQTT, or one of the words above. ON+300 is OFF again 300 seconds after the end of what started it.
  std::string command;
};

bool operator==(const ControlLink& a, const ControlLink& b);

constexpr size_t kMaxLinks = 64;
// Version 1 starts only with events, and never sets anything back.
constexpr int kLinksVersion = 2;
inline constexpr char kToggle[] = "TOGGLE";
inline constexpr char kBrighter[] = "BRIGHTER";
inline constexpr char kDarker[] = "DARKER";

// A line for the format, then one per link. It is the retained message on a topic of the
// bridge, and the copy in its flash.
std::string links_text(const std::vector<ControlLink>& links);
// BadVersion if this is no list of links. Skips a line that it can't read, one that is
// there twice, which would toggle twice, and what goes beyond kMaxLinks.
Result<std::vector<ControlLink>> parse_links(std::string_view text);

// Whether this value is what the link waits for. nullopt if it doesn't say, because it is
// no value or between the two limits: "above 60 57" begins above 60 and ends below 57.
std::optional<bool> is_met(const Entity& entity, std::string_view when, const Value& value);

struct LinkAction {
  std::string_view command;
  // How long after the end of what started it the opposite follows. nullopt for never.
  std::optional<uint32_t> back_after_s;
};
LinkAction parse_action(std::string_view command);
// What the bridge knows of a control, from reports, commands and the broker.
struct KnownState {
  std::optional<bool> on;
  std::optional<float> brightness;  // also of a light that is off
  bool from_broker = false;         // so it can be old
};
// From the message on the state topic of a control that can be on or off.
KnownState parse_known_state(std::string_view payload);
// The command for the device, with which the words above depend on how it is. Empty if there
// is nothing to do.
std::string command_for(std::string_view command, const KnownState& known);

// OFF for ON and for ON,brightness=20. Empty if nothing undoes the command.
std::string_view opposite(std::string_view command);

// Whether a link may set it: a light, a switch, a fan, or a cover that is no door.
bool can_be_linked(const Entity& entity);

}  // namespace e2m
