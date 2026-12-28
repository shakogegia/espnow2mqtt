#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "espnow2mqtt/description.h"
#include "espnow2mqtt/report.h"

namespace e2m {

enum class AttrType : uint8_t {
  Flag,     // 0 or 1
  Integer,  // 0 to max
  Decimal,
  Name,    // an index into names
  Option,  // an index into the options that the device gave, or kNoOption
};

// What an attribute means for one kind of entity.
struct AttrRule {
  EntityKind kind;
  Attr attr;
  const char* name;  // in the state and in commands
  AttrType type;
  bool in_state;
  bool in_command;
  uint32_t max = 0;  // of an Integer, or the number of names
  const char* const* names = nullptr;
};

// nullptr if this kind of entity doesn't have the attribute.
const AttrRule* find_rule(EntityKind kind, Attr attr);
const AttrRule* find_rule(EntityKind kind, std::string_view name);

// Lights, covers, valves, locks, fans, thermostats, sirens, humidifiers, water heaters and
// robots.
bool has_attributes(EntityKind kind);

inline bool is_robot(EntityKind kind) {
  return kind == EntityKind::Vacuum || kind == EntityKind::LawnMower;
}

// The index of a task in the options of the robot's Attr::Task, for a word such as START.
std::optional<float> find_task(const Entity& robot, std::string_view word);

// Whether it takes time to do what it is told, so that a command isn't its new state.
bool moves(EntityKind kind);

// Nobody wants one to open a long time after they asked for it, or for a stranger.
inline bool opens_a_door(const Entity& entity) {
  return entity.kind == EntityKind::Lock ||
         (entity.kind == EntityKind::Cover &&
          (entity.device_class == "door" || entity.device_class == "garage" ||
           entity.device_class == "gate"));
}

// Whether a command that comes late does more harm than one that is lost.
inline bool acts_now_or_never(const Entity& entity) {
  return opens_a_door(entity) || entity.kind == EntityKind::Siren ||
         entity.kind == EntityKind::InfraredEmitter ||
         entity.kind == EntityKind::RadioTransmitter || entity.kind == EntityKind::AlarmPanel ||
         is_robot(entity.kind);
}

// The options of an attribute, or nullptr if the entity doesn't list it.
const AttrSpec* find_spec(const Entity& entity, Attr attr);

// The rules for the attributes and the range of an entity in a description.
Result<void> check_attributes(const Entity& entity);
// Whether these values fit the entity.
Result<void> check_attributes(const Entity& entity, const Attributes& values);

// Adds the newer values to an older state. Values that contradict them go: a light
// that got a color has no color temperature any more. NaN removes a value.
void update_state(Attributes& state, const Attributes& newer);
// The same for commands that wait, where a cover that has to stop goes nowhere.
void update_command(EntityKind kind, Attributes& command, const Attributes& newer);

}  // namespace e2m
