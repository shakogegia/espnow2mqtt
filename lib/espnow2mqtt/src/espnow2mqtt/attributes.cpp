#include "espnow2mqtt/attributes.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace e2m {
namespace {

constexpr const char* kMotions[] = {"stopped", "opening", "closing"};
constexpr const char* kLockStates[] = {"LOCKED", "UNLOCKED", "LOCKING", "UNLOCKING",
                                       "JAMMED", "OPENING",  "OPEN"};
constexpr const char* kDirections[] = {"forward", "reverse"};
constexpr const char* kActions[] = {"off",    "idle", "heating",   "cooling",
                                    "drying", "fan",  "preheating", "defrosting"};
constexpr const char* kHumidifierActions[] = {"off", "idle", "humidifying", "drying"};
// The only ones that Home Assistant knows for a thermostat.
constexpr std::string_view kModes[] = {"off", "auto", "heat", "cool", "heat_cool", "dry", "fan_only"};

// The same for a water heater, and "on" for one that has no modes.
constexpr std::string_view kWaterModes[] = {"off",       "on",          "eco",        "electric",
                                            "gas",       "heat_pump",   "high_demand", "performance"};

constexpr const char* kVacuumStates[] = {"cleaning", "docked", "paused", "idle", "returning", "error"};
constexpr const char* kMowerStates[] = {"mowing", "docked", "paused", "idle", "returning", "error"};
// What a robot can do. A lawn mower has only the first ones.
constexpr std::string_view kTasks[] = {"start", "pause", "stop", "dock", "clean_spot", "locate"};
constexpr size_t kMowerTasks = 4;

constexpr uint32_t kMaxColor = 0xFFFFFF;
constexpr uint32_t kMaxMireds = 1000;
constexpr uint32_t kMaxSpeed = 0xFFFF;
constexpr uint32_t kMaxDuration = 24 * 60 * 60;

template <size_t N>
constexpr AttrRule named(EntityKind kind, Attr attr, const char* name, const char* const (&names)[N],
                         bool in_command) {
  return {kind, attr, name, AttrType::Name, true, in_command, N, names};
}

constexpr AttrRule kRules[] = {
    // kind             attribute                  name                   type  in state, command, max
    {EntityKind::Light, Attr::On, "state", AttrType::Flag, true, true},
    {EntityKind::Light, Attr::Brightness, "brightness", AttrType::Integer, true, true, 255},
    {EntityKind::Light, Attr::ColorTemp, "color_temp", AttrType::Integer, true, true, kMaxMireds},
    {EntityKind::Light, Attr::Color, "color", AttrType::Integer, true, true, kMaxColor},
    {EntityKind::Light, Attr::Effect, "effect", AttrType::Option, true, true},
    {EntityKind::Light, Attr::Transition, "transition", AttrType::Decimal, false, true},
    {EntityKind::Light, Attr::Flash, "flash", AttrType::Integer, false, true, kMaxDuration},

    {EntityKind::Cover, Attr::Position, "position", AttrType::Integer, true, true, 100},
    {EntityKind::Cover, Attr::Tilt, "tilt", AttrType::Integer, true, true, 100},
    named(EntityKind::Cover, Attr::Motion, "motion", kMotions, true),

    {EntityKind::Valve, Attr::Position, "position", AttrType::Integer, true, true, 100},
    named(EntityKind::Valve, Attr::Motion, "motion", kMotions, true),

    named(EntityKind::Lock, Attr::Lock, "state", kLockStates, true),
    {EntityKind::Lock, Attr::Latch, "latch", AttrType::Flag, false, true},

    {EntityKind::Fan, Attr::On, "state", AttrType::Flag, true, true},
    {EntityKind::Fan, Attr::Speed, "speed", AttrType::Integer, true, true, kMaxSpeed},
    {EntityKind::Fan, Attr::Oscillating, "oscillating", AttrType::Flag, true, true},
    named(EntityKind::Fan, Attr::Direction, "direction", kDirections, true),
    {EntityKind::Fan, Attr::Preset, "preset", AttrType::Option, true, true},

    {EntityKind::Climate, Attr::Mode, "mode", AttrType::Option, true, true},
    named(EntityKind::Climate, Attr::Action, "action", kActions, false),
    {EntityKind::Climate, Attr::CurrentTemperature, "current_temperature", AttrType::Decimal, true,
     false},
    {EntityKind::Climate, Attr::CurrentHumidity, "current_humidity", AttrType::Decimal, true, false},
    {EntityKind::Climate, Attr::TargetTemperature, "temperature", AttrType::Decimal, true, true},
    {EntityKind::Climate, Attr::TargetLow, "temperature_low", AttrType::Decimal, true, true},
    {EntityKind::Climate, Attr::TargetHigh, "temperature_high", AttrType::Decimal, true, true},
    {EntityKind::Climate, Attr::FanMode, "fan_mode", AttrType::Option, true, true},
    {EntityKind::Climate, Attr::SwingMode, "swing_mode", AttrType::Option, true, true},
    {EntityKind::Climate, Attr::Preset, "preset", AttrType::Option, true, true},
    {EntityKind::Climate, Attr::TargetHumidity, "humidity", AttrType::Integer, true, true, 100},

    {EntityKind::Siren, Attr::On, "state", AttrType::Flag, true, true},
    {EntityKind::Siren, Attr::Tone, "tone", AttrType::Option, true, true},
    {EntityKind::Siren, Attr::Volume, "volume", AttrType::Integer, true, true, 100},
    {EntityKind::Siren, Attr::Duration, "duration", AttrType::Integer, false, true, kMaxDuration},

    {EntityKind::Humidifier, Attr::On, "state", AttrType::Flag, true, true},
    {EntityKind::Humidifier, Attr::TargetHumidity, "humidity", AttrType::Integer, true, true, 100},
    {EntityKind::Humidifier, Attr::CurrentHumidity, "current_humidity", AttrType::Decimal, true,
     false},
    {EntityKind::Humidifier, Attr::Mode, "mode", AttrType::Option, true, true},
    named(EntityKind::Humidifier, Attr::Action, "action", kHumidifierActions, false),

    // Its mode says whether it is on, so a report never has On
    {EntityKind::WaterHeater, Attr::On, "power", AttrType::Flag, false, true},
    {EntityKind::WaterHeater, Attr::Mode, "mode", AttrType::Option, true, true},
    {EntityKind::WaterHeater, Attr::CurrentTemperature, "current_temperature", AttrType::Decimal,
     true, false},
    {EntityKind::WaterHeater, Attr::TargetTemperature, "temperature", AttrType::Decimal, true, true},

    named(EntityKind::Vacuum, Attr::Action, "state", kVacuumStates, false),
    {EntityKind::Vacuum, Attr::Task, "task", AttrType::Option, false, true},
    {EntityKind::Vacuum, Attr::FanMode, "fan_speed", AttrType::Option, true, true},

    named(EntityKind::LawnMower, Attr::Action, "state", kMowerStates, false),
    {EntityKind::LawnMower, Attr::Task, "task", AttrType::Option, false, true},
};

bool needs_range(Attr attr) {
  return attr == Attr::ColorTemp || attr == Attr::Speed || attr == Attr::TargetTemperature ||
         attr == Attr::TargetLow || attr == Attr::TargetHigh;
}

bool range_fits(const Entity& entity) {
  if (!entity.range) return false;
  const Range& range = *entity.range;
  if (!std::isfinite(range.min) || !std::isfinite(range.max) || !std::isfinite(range.step)) {
    return false;
  }
  switch (entity.kind) {
    case EntityKind::Light:
      return range.min >= 1 && range.max >= range.min && range.max <= kMaxMireds;
    case EntityKind::Fan:  // one speed is no choice, and Home Assistant refuses it
      return range.max >= 2 && range.max <= kMaxSpeed && range.max == std::floor(range.max);
    case EntityKind::Text:
      return range.min >= 0 && range.max >= range.min && range.max <= kMaxString;
    case EntityKind::Humidifier:
      return range.min >= 0 && range.max > range.min && range.max <= 100 && range.step > 0;
    default:
      return range.max > range.min && range.step > 0;
  }
}

template <size_t N>
bool is_one_of(const std::string_view (&names)[N], std::string_view name) {
  return std::find(std::begin(names), std::end(names), name) != std::end(names);
}

// Whether this command, such as CLEAN_SPOT, is for this task.
bool names_task(std::string_view word, std::string_view task) {
  return std::equal(word.begin(), word.end(), task.begin(), task.end(), [](char upper, char lower) {
    return lower == '_' ? upper == '_' : upper == lower - 'a' + 'A';
  });
}

bool option_fits(EntityKind kind, Attr attr, std::string_view option) {
  if (option.empty()) return false;
  if (attr == Attr::Task) {
    const auto end = kind == EntityKind::LawnMower ? kTasks + kMowerTasks : std::end(kTasks);
    return std::find(std::begin(kTasks), end, option) != end;
  }
  // Home Assistant sends the speed of a vacuum just like a task
  if (kind == EntityKind::Vacuum) {
    return std::none_of(std::begin(kTasks), std::end(kTasks),
                        [&](std::string_view task) { return names_task(option, task); });
  }
  if (kind == EntityKind::Climate && attr == Attr::Mode) return is_one_of(kModes, option);
  if (kind == EntityKind::WaterHeater && attr == Attr::Mode) return is_one_of(kWaterModes, option);
  // Home Assistant takes it for the number, and then doesn't find the tone.
  if (attr == Attr::Tone && option.find_first_not_of("0123456789") == option.npos) return false;
  // It means that there is none, and Home Assistant refuses it as the name of one.
  return (attr != Attr::Preset && attr != Attr::Mode) || (option != "none" && option != "None");
}

bool value_fits(const Entity& entity, const AttrRule& rule, float value) {
  if (!std::isfinite(value)) return false;
  if (rule.type == AttrType::Decimal) return true;
  if (value != std::floor(value)) return false;
  switch (rule.type) {
    case AttrType::Flag:
      return value == 0 || value == 1;
    case AttrType::Integer:
      return value >= 0 && value <= static_cast<float>(rule.max);
    case AttrType::Name:
      return value >= 0 && value < static_cast<float>(rule.max);
    default: {
      const AttrSpec* spec = find_spec(entity, rule.attr);
      return value == kNoOption ||
             (spec && value >= 0 && value < static_cast<float>(spec->options.size()));
    }
  }
}

void update(Attributes& old, const Attributes& newer) {
  auto replace = [&](Attr newest, Attr outdated) {
    if (newer.has(newest) && !newer.has(outdated)) old.remove(outdated);
  };
  replace(Attr::Color, Attr::ColorTemp);
  replace(Attr::ColorTemp, Attr::Color);
  replace(Attr::Speed, Attr::Preset);
  replace(Attr::Preset, Attr::Speed);
  for (const Attributes::Item& item : newer.items()) {
    if (std::isnan(item.value)) {
      old.remove(item.attr);
    } else {
      old.set(item.attr, item.value);
    }
  }
}

}  // namespace

const AttrRule* find_rule(EntityKind kind, Attr attr) {
  for (const AttrRule& rule : kRules) {
    if (rule.kind == kind && rule.attr == attr) return &rule;
  }
  return nullptr;
}

const AttrRule* find_rule(EntityKind kind, std::string_view name) {
  for (const AttrRule& rule : kRules) {
    if (rule.kind == kind && rule.name == name) return &rule;
  }
  return nullptr;
}

bool has_attributes(EntityKind kind) {
  return (kind >= EntityKind::Light && kind <= EntityKind::Climate) ||
         kind == EntityKind::Siren || kind == EntityKind::Humidifier ||
         kind == EntityKind::WaterHeater || is_robot(kind);
}

bool moves(EntityKind kind) {
  return kind == EntityKind::Cover || kind == EntityKind::Valve || kind == EntityKind::Lock ||
         is_robot(kind);
}

std::optional<float> find_task(const Entity& robot, std::string_view word) {
  const AttrSpec* spec = find_spec(robot, Attr::Task);
  for (size_t i = 0; spec && i < spec->options.size(); ++i) {
    if (names_task(word, spec->options[i])) return static_cast<float>(i);
  }
  return std::nullopt;
}

const AttrSpec* find_spec(const Entity& entity, Attr attr) {
  for (const AttrSpec& spec : entity.attributes) {
    if (spec.attr == attr) return &spec;
  }
  return nullptr;
}

Result<void> check_attributes(const Entity& entity) {
  if (!has_attributes(entity.kind)) {
    if (!entity.attributes.empty()) return Error::BadAttribute;
    const bool sized = entity.kind == EntityKind::Text && entity.range;
    return sized && !range_fits(entity) ? Result<void>(Error::MissingRange) : Result<void>();
  }
  // They belong to one of the attributes.
  if (!entity.options.empty()) return Error::BadAttribute;
  for (const AttrSpec& spec : entity.attributes) {
    const AttrRule* rule = find_rule(entity.kind, spec.attr);
    if (!rule || find_spec(entity, spec.attr) != &spec) return Error::BadAttribute;
    // An older bridge refuses it here, so a hint says it
    if (spec.attr == Attr::Flash) return Error::BadAttribute;
    if (rule->type == AttrType::Option) {
      if (spec.options.empty()) return Error::MissingOptions;
      if (spec.options.size() > 255) return Error::TooLarge;
      for (const std::string& option : spec.options) {
        if (!option_fits(entity.kind, spec.attr, option)) return Error::BadAttribute;
      }
    } else if (!spec.options.empty()) {
      return Error::BadAttribute;
    }
    if (needs_range(spec.attr) && !range_fits(entity)) return Error::MissingRange;
  }
  const bool has_mode = find_spec(entity, Attr::Mode) != nullptr;
  const bool needs_mode = entity.kind == EntityKind::Climate || entity.kind == EntityKind::WaterHeater;
  if (needs_mode && !has_mode) return Error::MissingOptions;
  if (is_robot(entity.kind) && !find_spec(entity, Attr::Task)) return Error::MissingOptions;
  // Home Assistant has no humidifier without a target
  const bool has_target = find_spec(entity, Attr::TargetHumidity) != nullptr;
  if (entity.kind == EntityKind::Humidifier && !has_target) return Error::BadAttribute;
  if (entity.kind == EntityKind::Humidifier && !range_fits(entity)) return Error::MissingRange;
  return {};
}

Result<void> check_attributes(const Entity& entity, const Attributes& values) {
  for (const Attributes::Item& item : values.items()) {
    const AttrRule* rule = find_rule(entity.kind, item.attr);
    if (!rule || !value_fits(entity, *rule, item.value)) return Error::BadValue;
  }
  return {};
}

void update_state(Attributes& state, const Attributes& newer) { update(state, newer); }

void update_command(EntityKind kind, Attributes& command, const Attributes& newer) {
  const bool turns_off = newer.get(Attr::On) == 0.0f;
  if (kind == EntityKind::Lock || newer.has(Attr::Motion) || turns_off) command = {};
  // It goes on in its last mode, or in the one that the command names
  if (kind == EntityKind::WaterHeater && newer.has(Attr::On)) command.remove(Attr::Mode);
  if (kind == EntityKind::WaterHeater && newer.has(Attr::Mode)) command.remove(Attr::On);
  if (newer.has(Attr::Position) || newer.has(Attr::Tilt)) command.remove(Attr::Motion);
  // After a flash, the light forgets what came with it. So what it should stay at wins
  if (newer.has(Attr::Flash) && !command.items().empty() && !command.has(Attr::Flash)) return;
  if (!newer.has(Attr::Flash) && command.has(Attr::Flash)) command = {};
  update(command, newer);
}

}  // namespace e2m
