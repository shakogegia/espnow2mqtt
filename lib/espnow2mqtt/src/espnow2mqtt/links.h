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
  // As in MQTT, or one of the words below. ON+300 is OFF again 300 seconds after the end of what started it.
  std::string command;
  std::string only_if{};  // see OnlyIf. Empty if the link always runs
};

bool operator==(const ControlLink& a, const ControlLink& b);

constexpr size_t kMaxLinks = 64;
// Version 1 starts only with events, and never sets anything back. Version 2 has no NEXT, and
// no TOGGLE that sets something back. Version 3 doesn't say what a link did, and can't try one.
// Version 4 has no OnlyIf, and never starts a link with one.
constexpr int kLinksVersion = 5;
inline constexpr char kToggle[] = "TOGGLE";
// Of a cover: open, stop, close and stop, one after the other
inline constexpr char kNext[] = "NEXT";
inline constexpr char kBrighter[] = "BRIGHTER";
inline constexpr char kDarker[] = "DARKER";

// A line for the format, then one per link. It is the retained message on a topic of the
// bridge, and the copy in its flash.
std::string links_text(const std::vector<ControlLink>& links);
// BadVersion if this is no list of links. Skips a line that it can't read, one that is
// there twice, which would toggle twice, and what goes beyond kMaxLinks.
Result<std::vector<ControlLink>> parse_links(std::string_view text);
// One line of that text.
std::string link_line(const ControlLink& link);
std::optional<ControlLink> parse_link(std::string_view line);

// Whether this value is what the link waits for. nullopt if it doesn't say, because it is
// no value or between the two limits: "above 60 57" begins above 60 and ends below 57.
std::optional<bool> is_met(const Entity& entity, std::string_view when, const Value& value);

// What has to be true when something starts a link: "246f28a1b2c5 lux below 40",
// "246f28ffffff light on" or "time 22:00 06:00".
struct OnlyIf {
  enum class Kind : uint8_t { On, Off, Above, Below, Time };
  Kind kind = Kind::On;
  Mac device{};  // this and the key are empty for a time
  std::string_view key;
  float limit = 0;
  // Minutes since midnight. It begins with the first one, and is over with the second
  uint16_t from = 0;
  uint16_t until = 0;
};
// It refers to the text. nullopt if that makes no sense.
std::optional<OnlyIf> parse_only_if(std::string_view text);
// Whether a value of the entity can say if it is true.
bool can_check(const OnlyIf& only_if, const Entity& entity);
// The value is 0 or 1 for what is off or on.
bool is_true(const OnlyIf& only_if, float value);
// The time is in minutes since midnight. It can be past midnight when it is over.
bool is_between(const OnlyIf& only_if, uint16_t time);
// The value of a sensor, or 0 and 1 for what is off or on. nullopt if it is none.
std::optional<float> number_of(const Value& value);
// The same from the message on its state topic.
std::optional<float> parse_number(std::string_view payload);

// What has to be added to the time in UTC for the clock on the wall. Home Assistant knows when
// that changes next, because the bridge has no list of time zones.
struct LocalTime {
  int32_t offset_s = 0;
  std::optional<int64_t> changes_at{};  // in seconds since 1970
  int32_t next_offset_s = 0;
  // In minutes since midnight
  uint16_t at(int64_t seconds) const;
};
// "3600", or "3600 1774746000 7200" with the next change and what to add from then on.
std::optional<LocalTime> parse_local_time(std::string_view text);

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
  // Of a cover: whether it opens or is open, or did so the last time that it moved
  std::optional<bool> up;
  bool moving = false;       // never from the broker, where it can be old
  bool from_broker = false;  // so it can be old
};
// From the message on the state topic of a control that can be on or off, or of a cover.
KnownState parse_known_state(std::string_view payload);
// The command for the device, with which the words above depend on how it is. Empty if there
// is nothing to do.
std::string command_for(std::string_view command, const KnownState& known);

// OFF for ON and for ON,brightness=20, and for TOGGLE, which only has to undo that it turned
// something on. Empty if nothing undoes the command.
std::string_view opposite(std::string_view command);

// Whether a link may set it: a light, a switch, a fan, or a cover that is no door.
bool can_be_linked(const Entity& entity);

}  // namespace e2m
