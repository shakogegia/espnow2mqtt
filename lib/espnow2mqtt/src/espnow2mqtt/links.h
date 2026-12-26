#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "espnow2mqtt/description.h"
#include "espnow2mqtt/error.h"
#include "espnow2mqtt/protocol.h"

namespace e2m {

// The user can let an event of one device set a control of another one. The bridge does
// that by itself, so it works without Home Assistant.
struct ControlLink {
  Mac source{};
  uint64_t key_mark = 0;   // of the source, so that nothing else can pair under its address
  std::string event;       // the key of the entity
  std::string event_type;  // one of its options
  Mac target{};
  std::string control;  // the key of the entity
  std::string command;  // as in MQTT, or kToggle
};

bool operator==(const ControlLink& a, const ControlLink& b);

constexpr size_t kMaxLinks = 64;
inline constexpr char kToggle[] = "TOGGLE";

// A line for the format, then one per link. It is the retained message on a topic of the
// bridge, and the copy in its flash.
std::string links_text(const std::vector<ControlLink>& links);
// BadVersion if this is no list of links. Skips a line that it can't read, one that is
// there twice, which would toggle twice, and what goes beyond kMaxLinks.
Result<std::vector<ControlLink>> parse_links(std::string_view text);

// Whether a link may set it: a light, a switch, a fan, or a cover that is no door.
bool can_be_linked(const Entity& entity);

}  // namespace e2m
