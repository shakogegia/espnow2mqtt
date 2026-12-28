// The entities that have several values: lights, covers, valves, locks, fans, thermostats, water heaters, humidifiers,
// sirens and robots

#include "espnow2mqtt_device.h"

#if defined(USE_ESP32) || defined(USE_ESP8266) || defined(USE_HOST)

#include <algorithm>
#include <cmath>
#include <iterator>
#include <type_traits>

#include "describe.h"
#include "espnow2mqtt/attributes.h"
#include "esphome/core/log.h"

namespace esphome::espnow2mqtt_device {

ESPHOME_LOG_TAG(TAG, "espnow2mqtt_device");

using e2m::Attr;
using e2m::Attributes;

/// A value that the entity doesn't have at the moment
static constexpr float NOTHING = NAN;

[[maybe_unused]] static float percent(float fraction) { return std::round(clamp(fraction, 0.0f, 1.0f) * 100.0f); }

/// Of a value in percent, which can also be unknown
[[maybe_unused]] static float whole_percent(float value) {
  return std::isfinite(value) ? std::round(clamp(value, 0.0f, 100.0f)) : NOTHING;
}

[[maybe_unused]] static float index_of(const std::vector<std::string> &options, std::string_view option) {
  const auto found = std::find(options.begin(), options.end(), option);
  return found == options.end() ? e2m::kNoOption : static_cast<float>(found - options.begin());
}

/// The option that a command chose, or an empty text
[[maybe_unused]] static std::string chosen(const std::vector<std::string> &options, std::optional<float> index) {
  return index && *index >= 0 && *index < options.size() ? options[static_cast<size_t>(*index)] : std::string();
}

/// None and none mean that there is no preset and no mode, so they can't be the name of one
[[maybe_unused]] static bool is_none(std::string_view option) { return option == "none" || option == "None"; }

template<typename E>
void Espnow2MqttDevice::add_with_attributes_(E *entity, Entry entry, std::function<Attributes()> values) {
  if constexpr (std::is_convertible_v<E *, EntityBase *>)
    entry.entity = entity;
  entry.report = [this, values = std::move(values)](uint8_t id) {
    if (this->usable_())
      this->device_->set(id, values());
  };
  entry.subscribe = [entity, report = entry.report](uint8_t id) {
    auto changed = [report, id](auto &&...) { report(id); };
    if constexpr (requires { entity->add_remote_values_callback(changed); }) {
      entity->add_remote_values_callback(changed);
    } else {
      entity->add_on_state_callback(changed);
    }
    report(id);
  };
  this->entries_.push_back(std::move(entry));
}

#ifdef USE_LIGHT
using light::ColorCapability;
using light::ColorMode;

/// The first of these modes that the light has
static ColorMode first_mode(const light::LightTraits &traits, std::initializer_list<ColorMode> modes) {
  for (const ColorMode mode : modes) {
    if (traits.supports_color_mode(mode))
      return mode;
  }
  return ColorMode::UNKNOWN;
}

static ColorMode white_mode(const light::LightTraits &traits) {
  return first_mode(traits, {ColorMode::COLOR_TEMPERATURE, ColorMode::COLD_WARM_WHITE, ColorMode::RGB_COLD_WARM_WHITE,
                             ColorMode::RGB_COLOR_TEMPERATURE});
}

static bool has_mireds(const light::LightTraits &traits) {
  return white_mode(traits) != ColorMode::UNKNOWN && traits.get_min_mireds() >= 1 &&
         std::floor(traits.get_max_mireds()) >= std::ceil(traits.get_min_mireds());
}

static uint32_t to_color(float red, float green, float blue) {
  const float most = std::max({red, green, blue});
  // The brightness is a value of its own, so the color is always as bright as it can be
  auto channel = [most](float value) { return static_cast<uint32_t>(std::lround(value / most * 255.0f)); };
  return most > 0 ? channel(red) << 16 | channel(green) << 8 | channel(blue) : 0xFFFFFF;
}

static Attributes values_of(light::LightState *light) {
  const light::LightTraits traits = light->get_traits();
  const light::LightColorValues &now = light->remote_values;
  const ColorMode mode = now.get_color_mode();
  Attributes values{{Attr::On, now.is_on()}};
  if (traits.supports_color_capability(ColorCapability::BRIGHTNESS))
    values.set(Attr::Brightness, std::round(now.get_brightness() * 255.0f));

  // Home Assistant knows a light in a color or in a white, but not in both at once
  float color = NOTHING;
  float mireds = NOTHING;
  if ((mode & ColorCapability::RGB) && (mode & ColorCapability::WHITE) &&
      !(mode & ColorCapability::COLOR_TEMPERATURE)) {
    const float colored = now.get_color_brightness();
    const float white = now.get_white();
    color = to_color(now.get_red() * colored + white, now.get_green() * colored + white,
                     now.get_blue() * colored + white);
  } else if ((mode & ColorCapability::RGB) && (now.get_color_brightness() > 0 || !has_mireds(traits))) {
    color = to_color(now.get_red(), now.get_green(), now.get_blue());
  } else if (has_mireds(traits)) {
    mireds = std::round(clamp(now.get_color_temperature(), std::ceil(traits.get_min_mireds()),
                              std::floor(traits.get_max_mireds())));
  } else if (traits.supports_color_capability(ColorCapability::RGB)) {
    color = 0xFFFFFF;
  }
  values.set(Attr::Color, color).set(Attr::ColorTemp, mireds);
  if (light->supports_effects())
    values.set(Attr::Effect, light->get_current_effect_index());
  return values;
}

static void set_color(light::LightCall &call, const light::LightTraits &traits, uint32_t color) {
  float red = (color >> 16 & 0xFF) / 255.0f;
  float green = (color >> 8 & 0xFF) / 255.0f;
  float blue = (color & 0xFF) / 255.0f;
  const float most = std::max({red, green, blue});
  if (most == 0)
    return;
  red /= most;
  green /= most;
  blue /= most;
  float white = std::min({red, green, blue});
  // A real white looks better than one from three colors
  if (white == 1.0f && traits.supports_color_mode(ColorMode::WHITE)) {
    call.set_color_mode(ColorMode::WHITE).set_white(1.0f);
    return;
  }
  const ColorMode mode = first_mode(
      traits, {ColorMode::RGB_WHITE, ColorMode::RGB, ColorMode::RGB_COLOR_TEMPERATURE, ColorMode::RGB_COLD_WARM_WHITE});
  float colored = 1.0f;
  if (mode == ColorMode::RGB_WHITE) {
    colored = 1.0f - white;
    if (colored > 0) {
      red = (red - white) / colored;
      green = (green - white) / colored;
      blue = (blue - white) / colored;
    }
  } else {
    white = 0.0f;
  }
  call.set_color_mode(mode).set_rgb(red, green, blue).set_color_brightness(colored);
  if (mode & ColorCapability::WHITE)
    call.set_white(white);
  if (mode & ColorCapability::COLD_WARM_WHITE)
    call.set_cold_white(0.0f).set_warm_white(0.0f);
}

static void set_mireds(light::LightCall &call, const light::LightTraits &traits, float mireds) {
  const ColorMode mode = white_mode(traits);
  call.set_color_mode(mode).set_color_temperature(clamp(mireds, traits.get_min_mireds(), traits.get_max_mireds()));
  if (mode & ColorCapability::RGB)
    call.set_color_brightness(0.0f);
  if (mode & ColorCapability::WHITE)
    call.set_white(1.0f);
}

void Espnow2MqttDevice::add(const char *key, light::LightState *light) {
  Entry entry{};
  entry.describe = [this, key, light] {
    e2m::Entity described = describe(e2m::EntityKind::Light, key, light);
    if (this->flash_lights_)
      described.hints |= e2m::kHintFlash;
    const light::LightTraits traits = light->get_traits();
    if (traits.supports_color_capability(ColorCapability::BRIGHTNESS)) {
      described.attributes.push_back({Attr::Brightness});
      described.attributes.push_back({Attr::Transition});
    }
    if (traits.supports_color_capability(ColorCapability::RGB))
      described.attributes.push_back({Attr::Color});
    if (has_mireds(traits)) {
      described.attributes.push_back({Attr::ColorTemp});
      described.range = e2m::Range{traits.get_min_mireds(), traits.get_max_mireds(), 1};
    }
    if (light->supports_effects()) {
      e2m::AttrSpec effect{Attr::Effect};
      for (size_t i = 0; i <= light->get_effect_count(); i++)
        effect.options.push_back(cut(light->get_effect_name_by_index(i)));  // the first is None
      described.attributes.push_back(std::move(effect));
    }
    return described;
  };
  entry.obey = [light](const e2m::Value &value) {
    const Attributes &wanted = std::get<Attributes>(value);
    const light::LightTraits traits = light->get_traits();
    light::LightCall call = light->make_call();
    if (const auto on = wanted.get(Attr::On))
      call.set_state(*on > 0);
    if (const auto brightness = wanted.get(Attr::Brightness))
      call.set_brightness(*brightness / 255.0f);
    if (const auto color = wanted.get(Attr::Color))
      set_color(call, traits, static_cast<uint32_t>(*color));
    if (const auto mireds = wanted.get(Attr::ColorTemp); mireds && has_mireds(traits))
      set_mireds(call, traits, *mireds);
    if (const auto effect = wanted.get(Attr::Effect); effect && *effect >= 0)
      call.set_effect(static_cast<uint32_t>(*effect));
    if (const auto seconds = wanted.get(Attr::Transition))
      call.set_transition_length(static_cast<uint32_t>(clamp(*seconds, 0.0f, 86400.0f) * 1000.0f));
    if (const auto seconds = wanted.get(Attr::Flash))
      call.set_flash_length(static_cast<uint32_t>(clamp(*seconds, 0.0f, 86400.0f) * 1000.0f));
    call.perform();
  };
  this->add_with_attributes_(light, std::move(entry), [light] { return values_of(light); });
}
#endif

#ifdef USE_COVER
void Espnow2MqttDevice::add(const char *key, cover::Cover *cover) {
  Entry entry{};
  entry.describe = [key, cover] {
    e2m::Entity described = describe(e2m::EntityKind::Cover, key, cover);
    const cover::CoverTraits traits = cover->get_traits();
    if (traits.get_supports_position())
      described.attributes.push_back({Attr::Position});
    if (traits.get_supports_tilt())
      described.attributes.push_back({Attr::Tilt});
    if (traits.get_supports_stop())
      described.attributes.push_back({Attr::Motion});
    return described;
  };
  entry.obey = [cover](const e2m::Value &value) {
    const Attributes &wanted = std::get<Attributes>(value);
    cover::CoverCall call = cover->make_call();
    if (wanted.has(Attr::Motion))
      call.set_command_stop();
    if (const auto position = wanted.get(Attr::Position))
      call.set_position(*position / 100.0f);
    if (const auto tilt = wanted.get(Attr::Tilt))
      call.set_tilt(*tilt / 100.0f);
    call.perform();
  };
  this->add_with_attributes_(cover, std::move(entry), [cover] {
    const cover::CoverTraits traits = cover->get_traits();
    // Without a state, Home Assistant lets the user open and close it at any time
    const bool only_assumed = traits.get_is_assumed_state() && !traits.get_supports_position();
    Attributes values{{Attr::Position, only_assumed ? NOTHING : percent(cover->position)}};
    if (traits.get_supports_tilt())
      values.set(Attr::Tilt, percent(cover->tilt));
    switch (cover->current_operation) {
      case cover::COVER_OPERATION_OPENING:
        return values.set(Attr::Motion, e2m::Motion::Opening);
      case cover::COVER_OPERATION_CLOSING:
        return values.set(Attr::Motion, e2m::Motion::Closing);
      default:
        return values.set(Attr::Motion, e2m::Motion::Stopped);
    }
  });
}
#endif

#ifdef USE_VALVE
void Espnow2MqttDevice::add(const char *key, valve::Valve *valve) {
  Entry entry{};
  entry.describe = [key, valve] {
    e2m::Entity described = describe(e2m::EntityKind::Valve, key, valve);
    const valve::ValveTraits traits = valve->get_traits();
    if (traits.get_supports_position())
      described.attributes.push_back({Attr::Position});
    if (traits.get_supports_stop())
      described.attributes.push_back({Attr::Motion});
    return described;
  };
  entry.obey = [valve](const e2m::Value &value) {
    const Attributes &wanted = std::get<Attributes>(value);
    valve::ValveCall call = valve->make_call();
    if (wanted.has(Attr::Motion))
      call.set_command_stop();
    if (const auto position = wanted.get(Attr::Position))
      call.set_position(*position / 100.0f);
    call.perform();
  };
  this->add_with_attributes_(valve, std::move(entry), [valve] {
    Attributes values{{Attr::Position, percent(valve->position)}};
    switch (valve->current_operation) {
      case valve::VALVE_OPERATION_OPENING:
        return values.set(Attr::Motion, e2m::Motion::Opening);
      case valve::VALVE_OPERATION_CLOSING:
        return values.set(Attr::Motion, e2m::Motion::Closing);
      default:
        return values.set(Attr::Motion, e2m::Motion::Stopped);
    }
  });
}
#endif

#ifdef USE_LOCK
static Attributes values_of(lock::Lock *lock) {
  switch (lock->state) {
    case lock::LOCK_STATE_LOCKED:
      return {{Attr::Lock, e2m::LockState::Locked}};
    case lock::LOCK_STATE_UNLOCKED:
      return {{Attr::Lock, e2m::LockState::Unlocked}};
    case lock::LOCK_STATE_JAMMED:
      return {{Attr::Lock, e2m::LockState::Jammed}};
    case lock::LOCK_STATE_LOCKING:
      return {{Attr::Lock, e2m::LockState::Locking}};
    case lock::LOCK_STATE_UNLOCKING:
      return {{Attr::Lock, e2m::LockState::Unlocking}};
    case lock::LOCK_STATE_OPENING:
      return {{Attr::Lock, e2m::LockState::Opening}};
    case lock::LOCK_STATE_OPEN:
      return {{Attr::Lock, e2m::LockState::Open}};
    default:
      return {{Attr::Lock, NOTHING}};
  }
}

void Espnow2MqttDevice::add(const char *key, lock::Lock *lock) {
  Entry entry{};
  entry.describe = [key, lock] {
    e2m::Entity described = describe(e2m::EntityKind::Lock, key, lock);
    if (lock->traits.get_supports_open())
      described.attributes.push_back({Attr::Latch});
    return described;
  };
  entry.obey = [lock](const e2m::Value &value) {
    const Attributes &wanted = std::get<Attributes>(value);
    if (wanted.has(Attr::Latch)) {
      lock->open();
    } else if (wanted.get(Attr::Lock) == static_cast<float>(e2m::LockState::Locked)) {
      lock->lock();
    } else if (wanted.get(Attr::Lock) == static_cast<float>(e2m::LockState::Unlocked)) {
      lock->unlock();
    }
  };
  this->add_with_attributes_(lock, std::move(entry), [lock] { return values_of(lock); });
}
#endif

#ifdef USE_FAN
/// Home Assistant refuses a fan with a single speed, which is only on and off
static bool has_speeds(const fan::FanTraits &traits) {
  return traits.supports_speed() && traits.supported_speed_count() >= 2;
}

static std::vector<std::string> presets_of(fan::Fan *fan) {
  std::vector<std::string> presets;
  const fan::FanTraits traits = fan->get_traits();
  if (traits.supports_preset_modes()) {
    for (const char *preset : traits.supported_preset_modes()) {
      if (!is_none(preset))
        presets.emplace_back(preset);
    }
  }
  return presets;
}

void Espnow2MqttDevice::add(const char *key, fan::Fan *fan) {
  Entry entry{};
  entry.describe = [key, fan] {
    e2m::Entity described = describe(e2m::EntityKind::Fan, key, fan);
    const fan::FanTraits traits = fan->get_traits();
    if (has_speeds(traits)) {
      described.attributes.push_back({Attr::Speed});
      described.range = e2m::Range{1, static_cast<float>(traits.supported_speed_count()), 1};
    }
    if (traits.supports_oscillation())
      described.attributes.push_back({Attr::Oscillating});
    if (traits.supports_direction())
      described.attributes.push_back({Attr::Direction});
    if (auto presets = presets_of(fan); !presets.empty())
      described.attributes.push_back({Attr::Preset, std::move(presets)});
    return described;
  };
  entry.obey = [fan](const e2m::Value &value) {
    const Attributes &wanted = std::get<Attributes>(value);
    fan::FanCall call = fan->make_call();
    if (const auto on = wanted.get(Attr::On))
      call.set_state(*on > 0);
    if (const auto speed = wanted.get(Attr::Speed))
      call.set_speed(static_cast<int>(*speed));
    if (const auto oscillating = wanted.get(Attr::Oscillating))
      call.set_oscillating(*oscillating > 0);
    if (const auto direction = wanted.get(Attr::Direction))
      call.set_direction(*direction > 0 ? fan::FanDirection::REVERSE : fan::FanDirection::FORWARD);
    if (const std::string preset = chosen(presets_of(fan), wanted.get(Attr::Preset)); !preset.empty())
      call.set_preset_mode(preset);
    call.perform();
  };
  this->add_with_attributes_(fan, std::move(entry), [fan] {
    const fan::FanTraits traits = fan->get_traits();
    Attributes values{{Attr::On, fan->state}};
    if (has_speeds(traits))
      values.set(Attr::Speed, fan->speed);
    if (traits.supports_oscillation())
      values.set(Attr::Oscillating, fan->oscillating);
    if (traits.supports_direction())
      values.set(Attr::Direction, fan->direction == fan::FanDirection::REVERSE);
    if (traits.supports_preset_modes())
      values.set(Attr::Preset, index_of(presets_of(fan), view(fan->get_preset_mode())));
    return values;
  });
}
#endif

#if defined(USE_CLIMATE) || defined(USE_WATER_HEATER)
/// More decimals would only be noise
[[maybe_unused]] static float tenths(float value) { return std::round(value * 10.0f) / 10.0f; }
#endif

#ifdef USE_CLIMATE
// Home Assistant's names, in the order of ESPHome's numbers. ESPHome finds them by name too
static constexpr const char *CLIMATE_MODES[] = {"off", "heat_cool", "cool", "heat", "fan_only", "dry", "auto"};
static constexpr const char *CLIMATE_FANS[] = {"on",   "off",    "auto",  "low",     "medium",
                                               "high", "middle", "focus", "diffuse", "quiet"};
static constexpr const char *CLIMATE_SWINGS[] = {"off", "both", "vertical", "horizontal"};
static constexpr const char *CLIMATE_PRESETS[] = {"none",    "home", "away",  "boost",
                                                  "comfort", "eco",  "sleep", "activity"};

template<typename E, size_t N> static std::string_view name_of(E value, const char *const (&names)[N]) {
  return static_cast<size_t>(value) < N ? names[static_cast<size_t>(value)] : "";
}

template<typename M, size_t N> static std::vector<std::string> names_of(const M &values, const char *const (&names)[N]) {
  std::vector<std::string> options;
  for (const auto value : values) {
    if (const std::string_view name = name_of(value, names); !name.empty())
      options.emplace_back(name);
  }
  return options;
}

static std::vector<std::string> fan_modes_of(const climate::ClimateTraits &traits) {
  std::vector<std::string> modes = names_of(traits.get_supported_fan_modes(), CLIMATE_FANS);
  for (const char *mode : traits.get_supported_custom_fan_modes())
    modes.emplace_back(mode);
  return modes;
}

static std::vector<std::string> presets_of(const climate::ClimateTraits &traits) {
  std::vector<std::string> presets = names_of(traits.get_supported_presets(), CLIMATE_PRESETS);
  for (const char *preset : traits.get_supported_custom_presets())
    presets.emplace_back(preset);
  presets.erase(std::remove_if(presets.begin(), presets.end(), is_none), presets.end());
  return presets;
}

static bool has_two_targets(const climate::ClimateTraits &traits) {
  return traits.has_feature_flags(climate::CLIMATE_SUPPORTS_TWO_POINT_TARGET_TEMPERATURE |
                                  climate::CLIMATE_REQUIRES_TWO_POINT_TARGET_TEMPERATURE);
}

static e2m::ClimateAction action_of(climate::ClimateAction action) {
  switch (action) {
    case climate::CLIMATE_ACTION_COOLING:
      return e2m::ClimateAction::Cooling;
    case climate::CLIMATE_ACTION_HEATING:
      return e2m::ClimateAction::Heating;
    case climate::CLIMATE_ACTION_IDLE:
      return e2m::ClimateAction::Idle;
    case climate::CLIMATE_ACTION_DRYING:
      return e2m::ClimateAction::Drying;
    case climate::CLIMATE_ACTION_FAN:
      return e2m::ClimateAction::Fan;
    case climate::CLIMATE_ACTION_DEFROSTING:
      return e2m::ClimateAction::Defrosting;
    default:
      return e2m::ClimateAction::Off;
  }
}

static Attributes values_of(climate::Climate *climate) {
  const climate::ClimateTraits traits = climate->get_traits();
  Attributes values;
  values.set(Attr::Mode,
             index_of(names_of(traits.get_supported_modes(), CLIMATE_MODES), name_of(climate->mode, CLIMATE_MODES)));
  if (traits.has_feature_flags(climate::CLIMATE_SUPPORTS_ACTION))
    values.set(Attr::Action, action_of(climate->action));
  if (traits.has_feature_flags(climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE))
    values.set(Attr::CurrentTemperature, tenths(climate->current_temperature));
  if (traits.has_feature_flags(climate::CLIMATE_SUPPORTS_CURRENT_HUMIDITY))
    values.set(Attr::CurrentHumidity, std::round(climate->current_humidity));
  if (traits.has_feature_flags(climate::CLIMATE_SUPPORTS_TARGET_HUMIDITY))
    values.set(Attr::TargetHumidity, whole_percent(climate->target_humidity));
  if (has_two_targets(traits)) {
    values.set(Attr::TargetLow, climate->target_temperature_low);
    values.set(Attr::TargetHigh, climate->target_temperature_high);
  } else {
    values.set(Attr::TargetTemperature, climate->target_temperature);
  }
  if (const auto modes = fan_modes_of(traits); !modes.empty()) {
    const bool standard = climate->fan_mode.has_value();
    values.set(Attr::FanMode, index_of(modes, standard ? name_of(*climate->fan_mode, CLIMATE_FANS)
                                                       : view(climate->get_custom_fan_mode())));
  }
  if (traits.get_supports_swing_modes()) {
    values.set(Attr::SwingMode, index_of(names_of(traits.get_supported_swing_modes(), CLIMATE_SWINGS),
                                         name_of(climate->swing_mode, CLIMATE_SWINGS)));
  }
  if (const auto presets = presets_of(traits); !presets.empty()) {
    const bool standard = climate->preset.has_value();
    values.set(Attr::Preset, index_of(presets, standard ? name_of(*climate->preset, CLIMATE_PRESETS)
                                                        : view(climate->get_custom_preset())));
  }
  return values;
}

void Espnow2MqttDevice::add(const char *key, climate::Climate *climate) {
  Entry entry{};
  entry.describe = [key, climate] {
    e2m::Entity described = describe(e2m::EntityKind::Climate, key, climate);
    const climate::ClimateTraits traits = climate->get_traits();
    auto &attributes = described.attributes;
    attributes.push_back({Attr::Mode, names_of(traits.get_supported_modes(), CLIMATE_MODES)});
    if (traits.has_feature_flags(climate::CLIMATE_SUPPORTS_ACTION))
      attributes.push_back({Attr::Action});
    if (traits.has_feature_flags(climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE))
      attributes.push_back({Attr::CurrentTemperature});
    if (traits.has_feature_flags(climate::CLIMATE_SUPPORTS_CURRENT_HUMIDITY))
      attributes.push_back({Attr::CurrentHumidity});
    if (traits.has_feature_flags(climate::CLIMATE_SUPPORTS_TARGET_HUMIDITY))
      attributes.push_back({Attr::TargetHumidity});
    if (has_two_targets(traits)) {
      attributes.push_back({Attr::TargetLow});
      attributes.push_back({Attr::TargetHigh});
    } else {
      attributes.push_back({Attr::TargetTemperature});
    }
    if (auto modes = fan_modes_of(traits); !modes.empty())
      attributes.push_back({Attr::FanMode, std::move(modes)});
    if (traits.get_supports_swing_modes())
      attributes.push_back({Attr::SwingMode, names_of(traits.get_supported_swing_modes(), CLIMATE_SWINGS)});
    if (auto presets = presets_of(traits); !presets.empty())
      attributes.push_back({Attr::Preset, std::move(presets)});
    described.range = e2m::Range{traits.get_visual_min_temperature(), traits.get_visual_max_temperature(),
                                 traits.get_visual_target_temperature_step()};
    if (traits.get_temperature_unit() == TemperatureUnit::FAHRENHEIT)
      described.unit = "°F";
    return described;
  };
  entry.obey = [climate](const e2m::Value &value) {
    const Attributes &wanted = std::get<Attributes>(value);
    const climate::ClimateTraits traits = climate->get_traits();
    climate::ClimateCall call = climate->make_call();
    if (const std::string mode = chosen(names_of(traits.get_supported_modes(), CLIMATE_MODES), wanted.get(Attr::Mode));
        !mode.empty())
      call.set_mode(mode);
    if (const auto target = wanted.get(Attr::TargetTemperature))
      call.set_target_temperature(*target);
    if (const auto low = wanted.get(Attr::TargetLow))
      call.set_target_temperature_low(*low);
    if (const auto high = wanted.get(Attr::TargetHigh))
      call.set_target_temperature_high(*high);
    if (const auto humidity = wanted.get(Attr::TargetHumidity)) {
      // Home Assistant offers 30 to 99 percent, whatever this one can do
      call.set_target_humidity(
          clamp(*humidity, traits.get_visual_min_humidity(), traits.get_visual_max_humidity()));
    }
    if (const std::string mode = chosen(fan_modes_of(traits), wanted.get(Attr::FanMode)); !mode.empty())
      call.set_fan_mode(mode);
    if (const std::string mode =
            chosen(names_of(traits.get_supported_swing_modes(), CLIMATE_SWINGS), wanted.get(Attr::SwingMode));
        !mode.empty())
      call.set_swing_mode(mode);
    if (const auto preset = wanted.get(Attr::Preset)) {
      if (*preset == e2m::kNoOption) {
        call.set_preset(climate::CLIMATE_PRESET_NONE);
      } else {
        call.set_preset(chosen(presets_of(traits), preset));
      }
    }
    call.perform();
  };
  this->add_with_attributes_(climate, std::move(entry), [climate] { return values_of(climate); });
}
#endif

#ifdef USE_WATER_HEATER
// Home Assistant's names, in the order of ESPHome's numbers. "on" is for a heater without modes
static constexpr const char *WATER_MODES[] = {"off", "eco", "electric", "performance", "high_demand", "heat_pump",
                                              "gas", "on"};
static constexpr size_t WATER_ON = 7;

static bool can_switch(const water_heater::WaterHeaterTraits &traits) {
  return traits.has_feature_flags(water_heater::WATER_HEATER_SUPPORTS_ON_OFF);
}

/// Home Assistant knows it as off only by its mode, so one that can go off gets that mode
static std::vector<std::string> modes_of(const water_heater::WaterHeaterTraits &traits) {
  std::vector<std::string> modes;
  if (can_switch(traits) && !traits.supports_mode(water_heater::WATER_HEATER_MODE_OFF))
    modes.emplace_back(WATER_MODES[water_heater::WATER_HEATER_MODE_OFF]);
  for (const water_heater::WaterHeaterMode mode : traits.get_supported_modes())
    modes.emplace_back(WATER_MODES[mode]);
  if (traits.get_supported_modes().empty())
    modes.emplace_back(WATER_MODES[WATER_ON]);
  return modes;
}

static bool has_target(const water_heater::WaterHeaterTraits &traits) {
  return traits.has_feature_flags(water_heater::WATER_HEATER_SUPPORTS_TARGET_TEMPERATURE) &&
         !traits.get_supports_two_point_target_temperature() &&
         traits.get_max_temperature() > traits.get_min_temperature();
}

static Attributes values_of(water_heater::WaterHeater *heater) {
  const water_heater::WaterHeaterTraits traits = heater->get_traits();
  size_t mode = traits.get_supported_modes().empty() ? WATER_ON : size_t{heater->get_mode()};
  if (can_switch(traits) && !heater->is_on())
    mode = water_heater::WATER_HEATER_MODE_OFF;
  Attributes values{{Attr::Mode, index_of(modes_of(traits), WATER_MODES[mode])}};
  if (traits.get_supports_current_temperature())
    values.set(Attr::CurrentTemperature, tenths(heater->get_current_temperature()));
  if (has_target(traits))
    values.set(Attr::TargetTemperature, heater->get_target_temperature());
  return values;
}

void Espnow2MqttDevice::add(const char *key, water_heater::WaterHeater *heater) {
  Entry entry{};
  entry.entity = heater;
  entry.describe = [key, heater] {
    e2m::Entity described = describe(e2m::EntityKind::WaterHeater, key, heater);
    const water_heater::WaterHeaterTraits traits = heater->get_traits();
    described.attributes.push_back({Attr::Mode, modes_of(traits)});
    if (can_switch(traits))
      described.attributes.push_back({Attr::On});
    if (traits.get_supports_current_temperature())
      described.attributes.push_back({Attr::CurrentTemperature});
    if (has_target(traits)) {
      described.attributes.push_back({Attr::TargetTemperature});
      const float step = traits.get_target_temperature_step();
      described.range =
          e2m::Range{traits.get_min_temperature(), traits.get_max_temperature(), step > 0 ? step : 1.0f};
    }
    if (traits.get_temperature_unit() == TemperatureUnit::FAHRENHEIT)
      described.unit = "°F";
    return described;
  };
  entry.obey = [heater](const e2m::Value &value) {
    const Attributes &wanted = std::get<Attributes>(value);
    const water_heater::WaterHeaterTraits traits = heater->get_traits();
    water_heater::WaterHeaterCall call = heater->make_call();
    if (const auto on = wanted.get(Attr::On))
      call.set_on(*on > 0);
    if (const std::string mode = chosen(modes_of(traits), wanted.get(Attr::Mode)); !mode.empty()) {
      const bool off = mode == WATER_MODES[water_heater::WATER_HEATER_MODE_OFF];
      if (can_switch(traits))
        call.set_on(!off);
      const bool has_mode = off ? traits.supports_mode(water_heater::WATER_HEATER_MODE_OFF) : mode != WATER_MODES[WATER_ON];
      if (has_mode)
        call.set_mode(mode);
    }
    if (const auto target = wanted.get(Attr::TargetTemperature))
      call.set_target_temperature(*target);
    call.perform();
  };
  entry.report = [this, heater](uint8_t id) {
    if (this->usable_() && heater->has_state())
      this->device_->set(id, values_of(heater));
  };
  // It calls nobody when it changes, unlike the others
  entry.subscribe = [this, heater, report = entry.report](uint8_t id) {
    report(id);
    this->set_interval(250, [heater, report, id, last = e2m::Attributes()]() mutable {
      Attributes now = heater->has_state() ? values_of(heater) : Attributes();
      if (now == last)
        return;
      last = std::move(now);
      report(id);
    });
  };
  this->entries_.push_back(std::move(entry));
}
#endif

#ifdef USE_ESPNOW2MQTT_HUMIDIFIER
#ifdef USE_SELECT
static std::vector<std::string> modes_of(select::Select *select) {
  std::vector<std::string> modes;
  for (const char *mode : select->traits.get_options()) {
    if (!is_none(mode))
      modes.push_back(cut(mode));
  }
  return modes;
}
#endif

void Humidifier::add_on_state_callback(const std::function<void()> &callback) {
  auto changed = [callback](auto &&...) { callback(); };
  this->on_->add_on_state_callback(changed);
  this->target_->add_on_state_callback(changed);
#ifdef USE_SENSOR
  if (this->humidity_ != nullptr)
    this->humidity_->add_on_state_callback(changed);
#endif
#ifdef USE_SELECT
  if (this->mode_ != nullptr)
    this->mode_->add_on_state_callback(changed);
#endif
#ifdef USE_BINARY_SENSOR
  if (this->running_ != nullptr)
    on_change(this->running_, callback);
#endif
}

e2m::Entity Humidifier::describe(const char *key) const {
  e2m::Entity described;
  described.kind = e2m::EntityKind::Humidifier;
  described.key = key;
  described.name = this->name_;
  described.icon = unless_empty(this->icon_);
  if (this->dries_)
    described.device_class = "dehumidifier";
  described.attributes.push_back({Attr::TargetHumidity});
  const float min = clamp(this->target_->traits.get_min_value(), 0.0f, 100.0f);
  const float max = clamp(this->target_->traits.get_max_value(), 0.0f, 100.0f);
  described.range = min < max ? e2m::Range{min, max, 1} : e2m::Range{0, 100, 1};
#ifdef USE_SENSOR
  if (this->humidity_ != nullptr)
    described.attributes.push_back({Attr::CurrentHumidity});
#endif
#ifdef USE_SELECT
  if (this->mode_ != nullptr) {
    if (auto modes = modes_of(this->mode_); !modes.empty())
      described.attributes.push_back({Attr::Mode, std::move(modes)});
  }
#endif
#ifdef USE_BINARY_SENSOR
  if (this->running_ != nullptr)
    described.attributes.push_back({Attr::Action});
#endif
  return described;
}

Attributes Humidifier::values() const {
  Attributes values{{Attr::On, this->on_->state},
                    {Attr::TargetHumidity, this->target_->has_state() ? whole_percent(this->target_->state) : NOTHING}};
#ifdef USE_SENSOR
  if (this->humidity_ != nullptr)
    values.set(Attr::CurrentHumidity, whole_percent(this->humidity_->state));
#endif
#ifdef USE_SELECT
  if (this->mode_ != nullptr)
    values.set(Attr::Mode, index_of(modes_of(this->mode_), cut(view(this->mode_->current_option()))));
#endif
#ifdef USE_BINARY_SENSOR
  if (this->running_ != nullptr) {
    e2m::HumidifierAction action = e2m::HumidifierAction::Off;
    if (this->on_->state)
      action = e2m::HumidifierAction::Idle;
    if (this->running_->state)
      action = this->dries_ ? e2m::HumidifierAction::Drying : e2m::HumidifierAction::Humidifying;
    values.set(Attr::Action, action);
  }
#endif
  return values;
}

void Humidifier::obey(const Attributes &wanted) {
  if (const auto target = wanted.get(Attr::TargetHumidity))
    this->target_->make_call().set_value(*target).perform();
#ifdef USE_SELECT
  if (this->mode_ != nullptr) {
    if (const std::string mode = chosen(modes_of(this->mode_), wanted.get(Attr::Mode)); !mode.empty())
      this->mode_->make_call().set_option(mode).perform();
  }
#endif
  if (const auto on = wanted.get(Attr::On))
    this->on_->control(*on > 0);
}

void Espnow2MqttDevice::add(const char *key, Humidifier *humidifier) {
  Entry entry{};
  entry.describe = [key, humidifier] { return humidifier->describe(key); };
  entry.obey = [humidifier](const e2m::Value &value) { humidifier->obey(std::get<Attributes>(value)); };
  this->add_with_attributes_(humidifier, std::move(entry), [humidifier] { return humidifier->values(); });
}
#endif

e2m::Entity Robot::describe(const char *key) const {
  e2m::Entity described;
  described.kind = this->kind_;
  described.key = key;
  described.name = this->name_;
  described.icon = unless_empty(this->icon_);
  described.attributes.push_back({Attr::Task, this->tasks_});
  if (!this->fan_speeds_.empty())
    described.attributes.push_back({Attr::FanMode, this->fan_speeds_});
  return described;
}

void Robot::obey(const Attributes &wanted) {
  if (const auto speed = wanted.get(Attr::FanMode)) {
    this->set_(Attr::FanMode, *speed);
    this->fan_speed_trigger_->trigger(chosen(this->fan_speeds_, speed));
  }
  if (const auto task = wanted.get(Attr::Task); task && *task < this->tasks_.size()) {
    const size_t index = static_cast<size_t>(*task);
    if (this->tasks_[index] != "locate") {
      // A start that still waits for something must not go on after a stop
      for (Trigger<> *trigger : this->task_triggers_)
        trigger->stop_action();
    }
    this->task_triggers_[index]->trigger();
  }
}

void Robot::set_state(const std::string &state) {
  const e2m::AttrRule &rule = *e2m::find_rule(this->kind_, Attr::Action);
  for (size_t i = 0; i < rule.max; ++i) {
    if (state == rule.names[i]) {
      this->set_(Attr::Action, i);
      return;
    }
  }
  ESP_LOGW(TAG, "%s: '%s' is not a state", this->name_, state.c_str());
}

void Robot::set_(Attr attr, float value) {
  if (this->values_.get(attr) == value)
    return;
  this->values_.set(attr, value);
  for (const auto &callback : this->callbacks_)
    callback();
}

void Vacuum::set_fan_speed(const std::string &speed) {
  const float index = index_of(this->fan_speeds_, speed);
  if (index == e2m::kNoOption) {
    ESP_LOGW(TAG, "%s: '%s' is not one of its fan speeds", this->name_, speed.c_str());
  } else {
    this->set_(Attr::FanMode, index);
  }
}

void Espnow2MqttDevice::add(const char *key, Robot *robot) {
  Entry entry{};
  entry.describe = [key, robot] { return robot->describe(key); };
  entry.obey = [robot](const e2m::Value &value) { robot->obey(std::get<Attributes>(value)); };
  this->add_with_attributes_(robot, std::move(entry), [robot] { return robot->values(); });
}

e2m::Entity Siren::describe(const char *key) const {
  e2m::Entity described;
  described.kind = e2m::EntityKind::Siren;
  described.key = key;
  described.name = this->name_;
  described.icon = unless_empty(this->icon_);
  if (!this->tones_.empty())
    described.attributes.push_back({Attr::Tone, this->tones_});
  if (this->has_volume_)
    described.attributes.push_back({Attr::Volume});
  described.attributes.push_back({Attr::Duration});
  return described;
}

Attributes Siren::values() const {
  Attributes values{{Attr::On, this->on_}};
  if (!this->tones_.empty())
    values.set(Attr::Tone, this->tone_);
  if (this->has_volume_)
    values.set(Attr::Volume, this->volume_);
  return values;
}

void Siren::obey(const Attributes &wanted) {
  this->tone_ = static_cast<uint8_t>(wanted.get(Attr::Tone).value_or(this->tone_));
  this->volume_ = wanted.get(Attr::Volume).value_or(this->volume_);
  this->on_ = wanted.get(Attr::On).value_or(this->on_) > 0;
  this->cancel_timeout("off");
  this->on_trigger_->stop_action();  // it can be a tune that goes on
  if (this->on_) {
    if (const auto seconds = wanted.get(Attr::Duration); seconds && *seconds > 0)
      this->set_timeout("off", static_cast<uint32_t>(*seconds * 1000.0f), [this] { this->turn_off(); });
    this->on_trigger_->trigger(this->tones_.empty() ? std::string() : this->tones_[this->tone_], this->volume_ / 100.0f);
  } else {
    this->off_trigger_->trigger();
  }
  for (const auto &callback : this->callbacks_)
    callback();
}

void Espnow2MqttDevice::add(const char *key, Siren *siren) {
  Entry entry{};
  entry.describe = [key, siren] { return siren->describe(key); };
  entry.obey = [siren](const e2m::Value &value) { siren->obey(std::get<Attributes>(value)); };
  this->add_with_attributes_(siren, std::move(entry), [siren] { return siren->values(); });
}

}  // namespace esphome::espnow2mqtt_device

#endif  // USE_ESP32 || USE_ESP8266 || USE_HOST
