#include "espnow2mqtt/discovery.h"

// An ESP8266 can only be a device. Its compiler lacks what the bridge needs.
#ifndef ESP8266

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <utility>

#include "espnow2mqtt/action.h"
#include "espnow2mqtt/alarm.h"
#include "espnow2mqtt/attributes.h"
#include "espnow2mqtt/date_time.h"
#include "espnow2mqtt/infrared.h"
#include "espnow2mqtt/links.h"
#include "espnow2mqtt/pairing.h"
#include "espnow2mqtt/radio.h"
#include "espnow2mqtt/state_cache.h"
#include "espnow2mqtt/units.h"

namespace e2m {
namespace {

constexpr std::string_view kOnOffKeying = "OOK";  // as Home Assistant calls it

// Other: it has a state, but Home Assistant has no state_topic for it.
enum class Feed : uint8_t { None, State, Event, Other };

struct Platform {
  EntityKind kind;
  std::string_view name;
  Feed feed;
  bool command;
  bool options;
  bool range;
  bool expires;
};

// expires: the platform accepts expire_after (only sensor and binary_sensor).
constexpr Platform kPlatforms[] = {
    // kind                    platform         feed         command options range  expires
    {EntityKind::Sensor,       "sensor",        Feed::State, false,  false,  false, true},
    {EntityKind::BinarySensor, "binary_sensor", Feed::State, false,  false,  false, true},
    {EntityKind::Event,        "event",         Feed::Event, false,  false,  false, false},
    {EntityKind::TextSensor,   "sensor",        Feed::State, false,  false,  false, true},
    {EntityKind::Number,       "number",        Feed::State, true,   false,  true,  false},
    {EntityKind::Switch,       "switch",        Feed::State, true,   false,  false, false},
    {EntityKind::Select,       "select",        Feed::State, true,   true,   false, false},
    {EntityKind::Button,       "button",        Feed::None,  true,   false,  false, false},
    {EntityKind::Light,        "light",         Feed::State, true,   false,  false, false},
    {EntityKind::Cover,        "cover",         Feed::State, true,   false,  false, false},
    {EntityKind::Valve,        "valve",         Feed::State, true,   false,  false, false},
    {EntityKind::Lock,         "lock",          Feed::State, true,   false,  false, false},
    {EntityKind::Fan,          "fan",           Feed::State, true,   false,  false, false},
    {EntityKind::Climate,      "climate",       Feed::Other, true,   false,  false, false},
    {EntityKind::Text,         "text",          Feed::State, true,   false,  true,  false},
    {EntityKind::Tag,          "tag",           Feed::Event, false,  false,  false, false},
    {EntityKind::Siren,        "siren",         Feed::State, true,   false,  false, false},
    {EntityKind::Humidifier,   "humidifier",    Feed::State, true,   false,  false, false},
    {EntityKind::Date,         "date",          Feed::State, true,   false,  false, false},
    {EntityKind::Time,         "time",          Feed::State, true,   false,  false, false},
    {EntityKind::DateTime,     "datetime",      Feed::State, true,   false,  false, false},
    {EntityKind::WaterHeater,  "water_heater",  Feed::Other, true,   false,  false, false},
    {EntityKind::InfraredEmitter,  "infrared",  Feed::None,  true,   false,  false, false},
    {EntityKind::InfraredReceiver, "infrared",  Feed::Event, false,  false,  false, false},
    {EntityKind::AlarmPanel, "alarm_control_panel", Feed::State, true, false, false, false},
    {EntityKind::Notify,       "notify",        Feed::None,  true,   false,  false, false},
    {EntityKind::Presence,     "device_tracker", Feed::State, false, false,  false, false},
    {EntityKind::Vacuum,       "vacuum",        Feed::State, true,   false,  false, false},
    {EntityKind::LawnMower,    "lawn_mower",    Feed::Other, true,   false,  false, false},
    {EntityKind::Picture,      "image",         Feed::None,  false,  false,  false, false},
    // Home Assistant has no entity for it, so it gets a topic for its values and nothing else
    {EntityKind::Action,       "",              Feed::None,  true,   false,  false, false},
    {EntityKind::RadioTransmitter, "radio_frequency", Feed::None,  true,  false, false, false},
    {EntityKind::RadioReceiver,    "radio_frequency", Feed::Event, false, false, false, false},
};

constexpr bool rows_follow_kind_values() {
  for (size_t i = 0; i < std::size(kPlatforms); ++i) {
    if (static_cast<size_t>(kPlatforms[i].kind) != i + 1) return false;
  }
  return true;
}
static_assert(rows_follow_kind_values());

const Platform& platform(EntityKind kind) { return kPlatforms[static_cast<size_t>(kind) - 1]; }

// Home Assistant's MQTT integration has no radio, and refuses a device with a component that it
// doesn't know. The integration of this project makes these entities: see radio_message()
bool is_in_discovery(EntityKind kind) { return !platform(kind).name.empty() && !is_radio(kind); }

struct OptionalField {
  std::optional<std::string> Entity::*member;
  const char* key;
};

constexpr OptionalField kOptionalFields[] = {
    {&Entity::unit, "unit_of_measurement"},
    {&Entity::device_class, "device_class"},
    {&Entity::state_class, "state_class"},
    {&Entity::entity_category, "entity_category"},
    {&Entity::icon, "icon"},
};

std::string quote(std::string_view s) {
  std::string out = "\"";
  for (char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char escape[7];
          std::snprintf(escape, sizeof escape, "\\u%04x", static_cast<unsigned>(c));
          out += escape;
        } else {
          out += c;
        }
    }
  }
  out += '"';
  return out;
}

std::string number(float value) {
  if (!std::isfinite(value)) return "null";
  char buf[32];
  std::to_chars_result result = std::to_chars(buf, buf + sizeof buf, value);
  return std::string(buf, result.ptr);
}

std::string string_array(const std::vector<std::string>& items) {
  std::string out = "[";
  for (size_t i = 0; i < items.size(); ++i) {
    if (i > 0) out += ',';
    out += quote(items[i]);
  }
  return out + "]";
}

// Writes one JSON object, nested ones included, into one string.
class JsonObject {
 public:
  JsonObject& raw(std::string_view key, std::string_view json) {
    name(key);
    json_ += json;
    return *this;
  }

  JsonObject& string(std::string_view key, std::string_view value) { return raw(key, quote(value)); }

  JsonObject& open(std::string_view key) { return raw(key, "{"); }
  JsonObject& close() {
    json_ += '}';
    return *this;
  }

  void reserve(size_t size) { json_.reserve(size); }
  bool empty() const { return json_.size() == 1; }

  // Ends the object. Call it once.
  std::string str() {
    json_ += '}';
    return std::move(json_);
  }

 private:
  void name(std::string_view key) {
    if (json_.back() != '{') json_ += ',';
    json_ += quote(key);
    json_ += ':';
  }

  std::string json_ = "{";
};

std::string diagnostics_topic(const Mac& device) {
  return "espnow2mqtt/" + mac_text(device) + "/diagnostics";
}

bool expires(const Description& description, const Entity& entity) {
  return platform(entity.kind).expires && description.expire_after_s > 0;
}

bool is_retained(const Description& description, const Entity& entity) {
  const Feed feed = platform(entity.kind).feed;
  return (feed == Feed::State || feed == Feed::Other) && !expires(description, entity);
}

// The template for one attribute of the state, or "None" while it is unknown.
std::string value_of(const char* name) {
  return std::string("{{ value_json.get('") + name + "') }}";
}

std::string command_with(const char* name) { return std::string(name) + "={{ value }}"; }

void add_temperature_unit(JsonObject& c, const Entity& entity) {
  c.string("temperature_unit", entity.unit && *entity.unit == "°F" ? "F" : "C")
      .raw("precision", "0.1");
}

// Every value of such an entity is in one JSON object on its state topic, and all
// commands go to its command topic. So a light gets its color and its brightness in one
// packet, and does not flash up in the old color.
struct AttributeWriter {
  JsonObject& c;
  const Entity& entity;
  const std::string state;
  const std::string command;

  void write() {
    switch (entity.kind) {
      case EntityKind::Light: return light();
      case EntityKind::Cover: return cover();
      case EntityKind::Valve: return valve();
      case EntityKind::Lock: return lock();
      case EntityKind::Fan: return fan();
      case EntityKind::Climate: return climate();
      case EntityKind::Siren: return siren();
      case EntityKind::WaterHeater: return water_heater();
      case EntityKind::Humidifier: return humidifier();
      case EntityKind::Vacuum: return vacuum();
      case EntityKind::LawnMower: return lawn_mower();
      default: return;
    }
  }

  bool listed(Attr attr) const { return find_spec(entity, attr) != nullptr; }

  // Home Assistant names the keys of a fan and a thermostat after one pattern each.
  void two_way(const std::string& prefix, const char* template_key, Attr attr) {
    const char* name = find_rule(entity.kind, attr)->name;
    c.string(prefix + "_state_topic", state)
        .string(prefix + template_key, value_of(name))
        .string(prefix + "_command_topic", command)
        .string(prefix + "_command_template", command_with(name));
  }

  void read_only(Attr attr, const char* topic, const char* template_key) {
    if (!listed(attr)) return;
    c.string(topic, state).string(template_key, value_of(find_rule(entity.kind, attr)->name));
  }

  void light() {
    std::string on = "ON";
    auto add = [&](const char* variable, const std::string& text) {
      on += std::string("{% if ") + variable + " is defined %}," + text + "{% endif %}";
    };
    // This light, unlike the other entities, wants its state in lowercase
    c.string("schema", "template")
        .string("state_template",
                "{{ {'ON': 'on', 'OFF': 'off'}.get(value_json.get('state')) }}");
    if (listed(Attr::Brightness)) {
      // Empty keeps the last one: this light has no way to forget it
      c.string("brightness_template", "{{ value_json.get('brightness', '') }}");
      add("brightness", "brightness={{ brightness }}");
    }
    if (listed(Attr::ColorTemp)) {
      c.string("color_temp_template", value_of("color_temp"))
          .raw("min_mireds", number(std::ceil(entity.range->min)))
          .raw("max_mireds", number(std::floor(entity.range->max)));
      add("color_temp", "color_temp={{ color_temp }}");
    }
    if (listed(Attr::Color)) {
      constexpr const char* kChannels[] = {"red_template", "green_template", "blue_template"};
      for (size_t i = 0; i < std::size(kChannels); ++i) {
        c.string(kChannels[i], "{{ (value_json.get('color') or [None] * 3)[" + std::to_string(i) + "] }}");
      }
      add("red", "color={{ '%02x%02x%02x' % (red, green, blue) }}");
    }
    if (listed(Attr::Transition)) add("transition", "transition={{ transition }}");
    // Home Assistant says only short or long. These are the times of ESPHome's own integration
    if (entity.hints & kHintFlash) add("flash", "flash={{ 10 if flash == 'long' else 2 }}");
    if (const AttrSpec* effect = find_spec(entity, Attr::Effect)) {
      c.string("effect_template", "{{ value_json.get('effect', '') }}")
          .raw("effect_list", string_array(effect->options));
      add("effect", "effect={{ effect }}");  // last, because it may have a comma
    }
    c.string("command_on_template", on)
        .string("command_off_template",
                listed(Attr::Transition)
                    ? "OFF{% if transition is defined %},transition={{ transition }}{% endif %}"
                    : "OFF");
  }

  void cover() {
    c.string("value_template", value_of("state"));
    if (!listed(Attr::Motion)) c.raw("payload_stop", "null");
    if (listed(Attr::Position)) {
      c.string("position_topic", state)
          .string("position_template", "{{ value_json.get('position', '') }}")
          .string("set_position_topic", command)
          .string("set_position_template", "position={{ position }}");
    }
    if (listed(Attr::Tilt)) {
      c.string("tilt_status_topic", state)
          .string("tilt_status_template", "{{ value_json.get('tilt', '') }}")
          .string("tilt_command_topic", command)
          .string("tilt_command_template", "tilt={{ tilt_position }}");
    }
  }

  void valve() {
    if (listed(Attr::Position)) {
      c.raw("reports_position", "true")
          .string("value_template", "{{ value if 'position' in value_json else None }}")
          .string("command_template",
                  "{{ value if value is string else 'position=%d' % value }}");
    } else {
      c.string("value_template", value_of("state"));
    }
    if (listed(Attr::Motion)) c.string("payload_stop", "STOP");
  }

  void lock() {
    c.string("value_template", value_of("state"));
    if (listed(Attr::Latch)) c.string("payload_open", "OPEN");
  }

  void fan() {
    c.string("state_value_template", value_of("state"));
    if (listed(Attr::Speed)) {
      two_way("percentage", "_value_template", Attr::Speed);
      c.raw("speed_range_max", number(entity.range->max));
    }
    if (listed(Attr::Oscillating)) {
      two_way("oscillation", "_value_template", Attr::Oscillating);
      c.string("payload_oscillation_on", "ON").string("payload_oscillation_off", "OFF");
    }
    if (listed(Attr::Direction)) two_way("direction", "_value_template", Attr::Direction);
    if (const AttrSpec* preset = find_spec(entity, Attr::Preset)) {
      two_way("preset_mode", "_value_template", Attr::Preset);
      c.raw("preset_modes", string_array(preset->options));
    }
  }

  void climate() {
    two_way("mode", "_state_template", Attr::Mode);
    c.raw("modes", string_array(find_spec(entity, Attr::Mode)->options));
    read_only(Attr::Action, "action_topic", "action_template");
    read_only(Attr::CurrentTemperature, "current_temperature_topic",
              "current_temperature_template");
    read_only(Attr::CurrentHumidity, "current_humidity_topic", "current_humidity_template");
    if (listed(Attr::TargetTemperature)) {
      two_way("temperature", "_state_template", Attr::TargetTemperature);
    }
    if (listed(Attr::TargetLow)) two_way("temperature_low", "_state_template", Attr::TargetLow);
    if (listed(Attr::TargetHigh)) two_way("temperature_high", "_state_template", Attr::TargetHigh);
    if (listed(Attr::TargetHumidity)) {
      two_way("target_humidity", "_state_template", Attr::TargetHumidity);
    }
    if (const AttrSpec* fan = find_spec(entity, Attr::FanMode)) {
      two_way("fan_mode", "_state_template", Attr::FanMode);
      c.raw("fan_modes", string_array(fan->options));
    }
    if (const AttrSpec* swing = find_spec(entity, Attr::SwingMode)) {
      two_way("swing_mode", "_state_template", Attr::SwingMode);
      c.raw("swing_modes", string_array(swing->options));
    }
    if (const AttrSpec* preset = find_spec(entity, Attr::Preset)) {
      two_way("preset_mode", "_value_template", Attr::Preset);
      c.raw("preset_modes", string_array(preset->options));
    }
    if (entity.range) {
      c.raw("min_temp", number(entity.range->min))
          .raw("max_temp", number(entity.range->max))
          .raw("temp_step", number(entity.range->step));
    }
    add_temperature_unit(c, entity);
  }

  void siren() {
    // It reads JSON, in which it knows only its own names
    std::string values = R"({"state":"{{ value_json.get('state') }}")";
    std::string on = "ON";
    c.raw("support_volume_set", listed(Attr::Volume) ? "true" : "false")
        .raw("support_duration", listed(Attr::Duration) ? "true" : "false");
    if (listed(Attr::Volume)) {
      values += R"({% if 'volume' in value_json %},"volume_level":{{ value_json['volume'] / 100 }}{% endif %})";
      on += "{% if volume_level is defined %},volume={{ (volume_level * 100) | round | int }}{% endif %}";
    }
    if (listed(Attr::Duration)) {
      on += "{% if duration is defined %},duration={{ duration }}{% endif %}";
    }
    if (const AttrSpec* tone = find_spec(entity, Attr::Tone)) {
      c.raw("available_tones", string_array(tone->options));
      values += R"({% if 'tone' in value_json %},"tone":{{ value_json['tone'] | to_json }}{% endif %})";
      on += "{% if tone is defined %},tone={{ tone }}{% endif %}";  // last, because it may have a comma
    }
    c.string("state_value_template", values + "}")
        .string("command_template", on)
        .string("command_off_template", "OFF");
  }

  void water_heater() {
    two_way("mode", "_state_template", Attr::Mode);
    c.raw("modes", string_array(find_spec(entity, Attr::Mode)->options));
    if (listed(Attr::On)) c.string("power_command_topic", command);
    read_only(Attr::CurrentTemperature, "current_temperature_topic",
              "current_temperature_template");
    if (listed(Attr::TargetTemperature)) {
      two_way("temperature", "_state_template", Attr::TargetTemperature);
      c.raw("min_temp", number(entity.range->min)).raw("max_temp", number(entity.range->max));
    }
    add_temperature_unit(c, entity);
  }

  void humidifier() {
    c.string("state_value_template", value_of("state"));
    two_way("target_humidity", "_state_template", Attr::TargetHumidity);
    c.raw("min_humidity", number(entity.range->min))
        .raw("max_humidity", number(entity.range->max));
    read_only(Attr::CurrentHumidity, "current_humidity_topic", "current_humidity_template");
    read_only(Attr::Action, "action_topic", "action_template");
    if (const AttrSpec* mode = find_spec(entity, Attr::Mode)) {
      two_way("mode", "_state_template", Attr::Mode);
      c.raw("modes", string_array(mode->options));
    }
  }

  void vacuum() {
    std::vector<std::string> features = find_spec(entity, Attr::Task)->options;
    for (std::string& feature : features) {
      if (feature == "dock") feature = "return_home";
    }
    if (const AttrSpec* speed = find_spec(entity, Attr::FanMode)) {
      features.push_back("fan_speed");
      // It has no template, so the name of the speed is the whole command
      c.string("set_fan_speed_topic", command).raw("fan_speed_list", string_array(speed->options));
    }
    c.raw("supported_features", string_array(features))
        .string("payload_start", "START")
        .string("payload_pause", "PAUSE")
        .string("payload_stop", "STOP")
        .string("payload_return_to_base", "DOCK")
        .string("payload_clean_spot", "CLEAN_SPOT")
        .string("payload_locate", "LOCATE");
  }

  void lawn_mower() {
    c.string("activity_state_topic", state)
        .string("activity_value_template", value_of(find_rule(entity.kind, Attr::Action)->name));
    for (const auto& [word, key] : {std::pair{"START", "start_mowing"}, {"PAUSE", "pause"},
                                    {"STOP", "stop"}, {"DOCK", "dock"}}) {
      if (!find_task(entity, word)) continue;
      c.string(std::string(key) + "_command_topic", command)
          .string(std::string(key) + "_command_template", word);
    }
  }
};

void add_attributes(JsonObject& c, const Mac& device, const Entity& entity) {
  AttributeWriter{c, entity, state_topic(device, entity.key), command_topic(device, entity.key)}.write();
}

// Home Assistant asks for a code and doesn't know the right one. If it did, everyone who
// can read the discovery message would know it, too.
void add_alarm(JsonObject& c, const Entity& entity) {
  std::vector<std::string> features;
  for (const std::string& option : entity.options) {
    if (is_alarm_feature(option)) features.push_back(option);
  }
  c.raw("supported_features", string_array(features));
  const bool text = entity.has_option(kAlarmCodeText);
  const bool code = text || entity.has_option(kAlarmCode);
  if (code) c.string("code", text ? "REMOTE_CODE_TEXT" : "REMOTE_CODE");
  c.raw("code_arm_required", code && entity.has_option(kAlarmCodeToArm) ? "true" : "false")
      .raw("code_trigger_required", "false")
      .string("command_template", "{{ action }}{% if code %} {{ code }}{% endif %}");
}

void add_hints(JsonObject& c, const Entity& entity) {
  const auto has = [&](EntityKind kind, uint8_t hint) {
    return entity.kind == kind && (entity.hints & hint);
  };
  if (entity.hints & kHintDisabled) c.raw("enabled_by_default", "false");
  if (has(EntityKind::Text, kHintPassword)) c.string("mode", "password");
  if (has(EntityKind::Number, kHintBox)) {
    c.string("mode", "box");
  } else if (has(EntityKind::Number, kHintSlider)) {
    c.string("mode", "slider");
  }
  // Home Assistant then has a button for on and one for off. It still takes what the device says
  if (has(EntityKind::Switch, kHintAssumed)) c.raw("optimistic", "true");
}

std::string bridge_availability(const BridgeId& bridge) {
  return JsonObject().string("topic", bridge.topic(kAvailabilityPart)).str();
}

std::string hertz(float khz) { return std::to_string(std::llround(double{khz} * 1000)); }

std::string component(const Mac& device, const BridgeId& bridge, const Description& description,
                      const Entity& entity) {
  const Platform& p = platform(entity.kind);
  JsonObject c;
  // Home Assistant puts the name of the device in front of it, and would show "Lamp Lamp"
  const bool is_the_device = entity.name.empty() || entity.name == description.name;
  c.string("platform", p.name)
      .raw("name", is_the_device ? "null" : quote(entity.name))
      .string("unique_id", device_id(device) + "_" + entity.key);
  switch (p.feed) {
    case Feed::State:
      c.string("state_topic", state_topic(device, entity.key));
      break;
    case Feed::Event:
      if (entity.kind == EntityKind::Tag) {
        c.string("topic", event_topic(device, entity.key))
            .string("value_template", "{{ value_json['tag'] }}");
      } else if (entity.kind == EntityKind::InfraredReceiver ||
                 entity.kind == EntityKind::RadioReceiver) {
        c.string("state_topic", event_topic(device, entity.key)).string("schema", "receiver");
      } else {
        c.string("state_topic", event_topic(device, entity.key))
            .raw("event_types", string_array(entity.options))
            // Else an old press would start automations again when the device comes back
            .raw("availability", "[" + bridge_availability(bridge) + "]");
      }
      break;
    case Feed::Other:
    case Feed::None:
      break;
  }
  if (p.command) c.string("command_topic", command_topic(device, entity.key));
  if (entity.kind == EntityKind::InfraredEmitter) {
    // Not as JSON, which is longer. The timings contain the repeats
    c.string("schema", "emitter")
        .string("command_template", "{{ ([modulation or 0] + timings) | join(',') }}");
  }
  if (entity.kind == EntityKind::RadioTransmitter) c.string("schema", "transmitter");
  if (is_radio(entity.kind) && entity.range) {
    c.raw("min_frequency", hertz(entity.range->min)).raw("max_frequency", hertz(entity.range->max));
  }
  if (entity.kind == EntityKind::AlarmPanel) add_alarm(c, entity);
  if (entity.kind == EntityKind::Picture) {
    // The integration puts the pieces of a picture together and publishes the whole one there
    c.string("image_topic", image_topic(device, entity.key)).string("content_type", "image/jpeg");
  }
  if (entity.kind == EntityKind::Presence) {
    // Nobody leaves because the bridge is off, so it doesn't use the topics of the others
    c.string("source_type", "router")
        .raw("availability", "[" + JsonObject()
                                       .string("topic", state_topic(device, entity.key))
                                       .string("value_template", "online")
                                       .str() + "]");
  }
  if (p.options) c.raw("options", string_array(entity.options));
  if (entity.kind == EntityKind::Text) {
    c.raw("min", number(entity.range ? entity.range->min : 0))
        .raw("max", number(entity.range ? entity.range->max : kMaxString));
  } else if (p.range && entity.range) {
    c.raw("min", number(entity.range->min))
        .raw("max", number(entity.range->max))
        // Home Assistant refuses a number with a smaller one
        .raw("step", number(std::max(entity.range->step, 0.001f)));
  }
  if (has_attributes(entity.kind)) add_attributes(c, device, entity);
  for (const OptionalField& field : kOptionalFields) {
    const bool has_unit = p.feed == Feed::Other;  // among its attributes
    if (field.member == &Entity::unit && has_unit) continue;
    // Better a sensor without its class than none
    if (field.member == &Entity::device_class && entity.kind == EntityKind::Sensor && entity.unit &&
        entity.device_class && !unit_fits(*entity.device_class, *entity.unit)) {
      continue;
    }
    if (entity.*field.member) c.string(field.key, *(entity.*field.member));
  }
  if (entity.decimals) {
    c.raw("suggested_display_precision", std::to_string(*entity.decimals));
  }
  add_hints(c, entity);
  if (expires(description, entity)) {
    c.raw("expire_after", std::to_string(description.expire_after_s));
  }
  return c.str();
}

// The entities that the library adds to every device. now() in a value_template
// is the time at which Home Assistant got the message.
struct LibraryEntity {
  const char* key;
  const char* platform;
  const char* name;
  const char* template_;  // nullptr for a button
  const char* device_class;
  const char* unit;
  const char* category;
};

constexpr LibraryEntity kLibraryEntities[] = {
    {kForgetKey, "button", "Forget device", nullptr, nullptr, nullptr, "config"},
    {"e2m_rssi", "sensor", "Signal strength", "{{ value_json['rssi'] }}", "signal_strength", "dBm",
     "diagnostic"},
    {"e2m_loss", "sensor", "Packet loss", "{{ value_json['loss'] }}", nullptr, "%", "diagnostic"},
    {"e2m_route", "sensor", "Connected through", "{{ value_json['route'] }}", nullptr, nullptr,
     "diagnostic"},
    {"e2m_last_seen", "sensor", "Last seen", "{{ now().isoformat() }}", "timestamp", nullptr,
     "diagnostic"},
    // Home Assistant ignores the empty text that the other diagnostics messages give
    {"e2m_start", "event", "Start",
     "{% if value_json.start is defined %}{{ {'event_type': value_json.start} | tojson }}{% endif %}",
     nullptr, nullptr, "diagnostic"},
};

// What start_name() can give
constexpr char kStartNames[] =
    R"(["power","reset","restart","crash","watchdog","brownout","other"])";

// The bridge and the device must both be there.
std::string device_availability(const Mac& device, const BridgeId& bridge) {
  return "[" + bridge_availability(bridge) + "," +
         JsonObject()
             .string("topic", reachable_topic(device))
             .string("value_template", "{{ 'offline' if value == 'offline' else 'online' }}")
             .str() +
         "]";
}

// These stay when the device is gone. They say since when, and Forget device removes it.
std::string library_component(const Mac& device, const BridgeId& bridge,
                              const LibraryEntity& entity) {
  JsonObject c;
  c.string("platform", entity.platform)
      .string("name", entity.name)
      .string("unique_id", device_id(device) + "_" + entity.key)
      .raw("availability", "[" + bridge_availability(bridge) + "]");
  if (entity.template_) {
    c.string("state_topic", diagnostics_topic(device)).string("value_template", entity.template_);
  } else {
    c.string("command_topic", command_topic(device, entity.key));
  }
  if (entity.unit) c.string("unit_of_measurement", entity.unit).string("state_class", "measurement");
  if (entity.device_class) c.string("device_class", entity.device_class);
  if (std::string_view(entity.platform) == "event") c.raw("event_types", kStartNames);
  return c.string("entity_category", entity.category).str();
}

// Home Assistant identifies a component by its key and its platform.
bool same_component(const Entity& a, const Entity& b) {
  // It can't make an emitter of a receiver
  const bool same_schema = !comes_in_parts(a.kind) || a.kind == b.kind;
  return a.key == b.key && platform(a.kind).name == platform(b.kind).name && same_schema;
}

// If Home Assistant keeps what it has for an entity of the description before. For an entity
// that it never had, such as an Action, there is nothing to take away.
bool has_component(const Description& description, const Entity& entity) {
  if (!is_in_discovery(entity.kind)) return true;
  return std::any_of(description.entities.begin(), description.entities.end(),
                     [&](const Entity& e) { return same_component(e, entity); });
}

bool loses_updates(const Description& description, const Description& previous) {
  return description.product.empty() && !previous.product.empty();
}

std::string origin_info() {
  return JsonObject().string("name", "espnow2mqtt").string("sw_version", kLibraryVersion).str();
}

// How Home Assistant shows an update message. ESPHome numbers a build by its time, in seconds since
// 1970, and only Home Assistant knows the time zone. Two builds of one minute get the seconds too,
// because Home Assistant takes equal texts as the same version. A number that somebody chose stays,
// such as 5 or 2026122801, which would be a time in the future. The message itself has the numbers,
// for the integration.
constexpr std::string_view kUpdateTemplate =
    "{%- macro version(text, seconds='') -%}"
    "{%- set build = text | regex_findall('build ([0-9]{10})[)]?$') | first | default(0) | int -%}"
    "{%- if 1700000000 < build < as_timestamp(now()) + 86400 -%}"
    "{{ text | replace('build ' ~ build, build | timestamp_custom('%-d %b %Y, %H:%M' ~ seconds)) }}"
    "{%- else -%}{{ text }}{%- endif -%}"
    "{%- endmacro -%}"
    "{%- if value_json is defined -%}"
    "{%- set u = value_json -%}"
    "{%- set old, new = u.installed_version, u.latest_version -%}"
    "{%- set s = ':%S' if old != new and version(old) == version(new) else '' -%}"
    "{%- set waits = u.in_progress and u.update_percentage is none -%}"
    "{{ dict(u, installed_version=version(old, s), latest_version=version(new, s), release_summary="
    "'This waits for the device. If it sleeps, the update starts when it wakes up.' if waits "
    "else u.release_summary) | to_json }}"
    "{%- endif -%}";

// Everything up to the components. A payload is up to 24 KB, a good part of the
// bridge's free RAM, so it gets one buffer that rarely has to grow.
JsonObject open_payload(const Mac& device, const BridgeId& bridge, const Description& description,
                        size_t components) {
  constexpr size_t kComponentSize = 350;
  JsonObject json;
  json.reserve((components + std::size(kLibraryEntities) + 1) * kComponentSize +
               (description.product.empty() ? 0 : kUpdateTemplate.size()));
  json.open("device")
      .raw("identifiers", string_array({device_id(device)}))
      .string("name", description.name)
      .string("model", description.model)
      .string("sw_version", description.sw_version)
      .string("via_device", bridge_id(bridge.mac));
  // Home Assistant uses it only for a device that it sees for the first time
  if (!description.area.empty()) json.string("suggested_area", description.area);
  json.close()
      .raw("origin", origin_info())
      .raw("availability", device_availability(device, bridge))
      .string("availability_mode", "all")
      .open("components");
  return json;
}

std::string close_payload(const Mac& device, const BridgeId& bridge, const Description& description,
                          JsonObject& json) {
  for (const LibraryEntity& entity : kLibraryEntities) {
    json.raw(entity.key, library_component(device, bridge, entity));
  }
  if (!description.product.empty()) {
    json.raw(kUpdateKey, JsonObject()
                             .string("platform", "update")
                             .string("name", "Firmware")
                             .string("unique_id", device_id(device) + "_" + kUpdateKey)
                             .string("state_topic", update_topic(device))
                             .string("value_template", kUpdateTemplate)
                             .string("command_topic", command_topic(device, kUpdateKey))
                             .string("payload_install", "INSTALL")
                             .string("device_class", "firmware")
                             .string("entity_category", "config")
                             .str());
  }
  return json.close().str();
}

// A component with only a platform tells Home Assistant to remove it. One
// message can't remove a component and add its key on another platform, so that
// has to wait for the next message. This one has nothing else: Home Assistant
// skips the rest of the next message when it finds a component there that it
// is still busy with.
std::string removal_payload(const Mac& device, const BridgeId& bridge, const Description& description,
                            const Description& previous) {
  // A component with only a platform takes about a fifth of a whole one.
  JsonObject json = open_payload(device, bridge, description, previous.entities.size() / 5);
  for (const Entity& old : previous.entities) {
    if (has_component(description, old)) continue;
    json.raw(old.key, JsonObject().string("platform", platform(old.kind).name).str());
  }
  if (loses_updates(description, previous)) {
    json.raw(kUpdateKey, JsonObject().string("platform", "update").str());
  }
  return json.close().str();
}

std::string config_topic(const std::string& id) { return "homeassistant/device/" + id + "/config"; }

// The JSON object with the state of a light and the like. What is unknown is not in it.
std::string attributes_text(const Entity& entity, const Attributes& values) {
  JsonObject json;
  if (entity.kind == EntityKind::Vacuum) {
    // Home Assistant keeps the last value of what is missing
    if (!values.has(Attr::Action)) json.raw("state", "null");
    if (!values.has(Attr::FanMode)) json.raw("fan_speed", "null");
  }
  if (entity.kind == EntityKind::Cover || entity.kind == EntityKind::Valve) {
    const std::optional<float> motion = values.get(Attr::Motion);
    const std::optional<float> position = values.get(Attr::Position);
    if (motion && *motion > 0) {
      json.string("state", find_rule(entity.kind, Attr::Motion)->names[static_cast<size_t>(*motion)]);
    } else if (position) {
      json.string("state", *position > 0 ? "open" : "closed");
    }
  }
  for (const Attributes::Item& item : values.items()) {
    const AttrRule& rule = *find_rule(entity.kind, item.attr);
    if (!rule.in_state || item.attr == Attr::Motion) continue;
    switch (rule.type) {
      case AttrType::Flag:
        json.string(rule.name, item.value > 0 ? "ON" : "OFF");
        break;
      case AttrType::Name:
        json.string(rule.name, rule.names[static_cast<size_t>(item.value)]);
        break;
      case AttrType::Option:
        if (item.value >= 0) {
          json.string(rule.name,
                      find_spec(entity, item.attr)->options[static_cast<size_t>(item.value)]);
        }
        break;
      case AttrType::Integer:
        if (item.attr == Attr::Color) {
          const auto color = static_cast<uint32_t>(item.value);
          json.raw(rule.name, "[" + std::to_string(color >> 16) + "," +
                                  std::to_string(color >> 8 & 0xFF) + "," +
                                  std::to_string(color & 0xFF) + "]");
          break;
        }
        [[fallthrough]];
      case AttrType::Decimal:
        json.raw(rule.name, number(item.value));
        break;
    }
  }
  return json.str();
}

std::string state_text(const Entity& entity, const Value& value) {
  if (has_attributes(entity.kind)) {
    const Attributes* values = std::get_if<Attributes>(&value);
    return attributes_text(entity, values ? *values : Attributes());
  }
  if (const bool* b = std::get_if<bool>(&value)) return *b ? "ON" : "OFF";
  if (const int32_t* i = std::get_if<int32_t>(&value)) return std::to_string(*i);
  if (const std::string* s = std::get_if<std::string>(&value)) return *s;
  if (const EnumIndex* e = std::get_if<EnumIndex>(&value); e && entity.kind == EntityKind::AlarmPanel) {
    return std::string(alarm_state_name(static_cast<AlarmState>(e->index)));
  }
  if (const EnumIndex* e = std::get_if<EnumIndex>(&value)) return entity.options[e->index];
  if (const float* f = std::get_if<float>(&value); f && std::isfinite(*f)) return number(*f);
  return "None";  // unknown, for every platform of Home Assistant that has a state
}

std::string timings_array(const std::vector<int32_t>& timings) {
  std::string text = "[";
  for (const int32_t timing : timings) {
    if (text.size() > 1) text += ',';
    text += std::to_string(timing);
  }
  return text + "]";
}

std::string signal_text(const Signal& signal) {
  JsonObject json;
  if (signal.frequency > 0) json.raw("modulation", std::to_string(signal.frequency));
  return json.raw("timings", timings_array(signal.timings)).str();
}

std::string radio_text(const RadioSignal& signal) {
  JsonObject json;
  if (signal.frequency > 0) json.raw("frequency", std::to_string(signal.frequency));
  return json.string("modulation", kOnOffKeying)
      .raw("timings", timings_array(signal.timings))
      .str();
}

// Reads numbers with commas between them.
class Numbers {
 public:
  explicit Numbers(std::string_view text) : at_(text.data()), end_(text.data() + text.size()) {}

  template <class T>
  bool first(T& number) {
    const std::from_chars_result parsed = std::from_chars(at_, end_, number);
    at_ = parsed.ptr;
    return parsed.ec == std::errc();
  }

  template <class T>
  bool next(T& number) {
    return at_ != end_ && *at_++ == ',' && first(number);
  }

  bool rest(std::vector<int32_t>& timings) {
    while (at_ != end_) {
      int32_t timing = 0;
      if (!next(timing)) return false;
      timings.push_back(timing);
    }
    return true;
  }

 private:
  const char* at_;
  const char* end_;
};

template <class S>
Result<Value> signal_value(const S& signal) {
  Result<Bytes> content = encode(signal);
  return content ? Result<Value>(Part{0, 1, std::move(*content)}) : content.error();
}

// The frequency and the timings, with commas between them.
Result<Value> parse_signal(std::string_view text) {
  Signal signal;
  Numbers numbers(text);
  if (!numbers.first(signal.frequency) || !numbers.rest(signal.timings)) return Error::BadValue;
  return signal_value(signal);
}

// The modulation, the frequency, how often to send it, and the timings.
Result<Value> parse_radio_signal(std::string_view text) {
  const size_t comma = text.find(',');
  if (comma == text.npos || text.substr(0, comma) != kOnOffKeying) return Error::BadValue;
  RadioSignal signal;
  Numbers numbers(text.substr(comma + 1));
  if (!numbers.first(signal.frequency) || signal.frequency == 0 || !numbers.next(signal.times) ||
      !numbers.rest(signal.timings)) {
    return Error::BadValue;
  }
  return signal_value(signal);
}

}  // namespace

std::string mac_text(const Mac& mac) {
  char buf[13];
  std::snprintf(buf, sizeof buf, "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3],
                mac[4], mac[5]);
  return buf;
}

std::string device_id(const Mac& device) { return "espnow2mqtt_" + mac_text(device); }

std::string bridge_id(const Mac& bridge) { return "espnow2mqtt_bridge_" + mac_text(bridge); }

std::string discovery_topic(const Mac& device) { return config_topic(device_id(device)); }

std::string bridge_discovery_topic(const Mac& bridge) { return config_topic(bridge_id(bridge)); }

std::string state_topic(const Mac& device, std::string_view key) {
  return "espnow2mqtt/" + mac_text(device) + "/state/" + std::string(key);
}

std::string event_topic(const Mac& device, std::string_view key) {
  return "espnow2mqtt/" + mac_text(device) + "/event/" + std::string(key);
}

std::string image_topic(const Mac& device, std::string_view key) {
  return "espnow2mqtt/" + mac_text(device) + "/image/" + std::string(key);
}

std::string command_topic(const Mac& device, std::string_view key) {
  return "espnow2mqtt/" + mac_text(device) + "/set/" + std::string(key);
}

std::string discovery_payload(const Mac& device, const BridgeId& bridge,
                              const Description& description) {
  JsonObject json = open_payload(device, bridge, description, description.entities.size());
  for (const Entity& entity : description.entities) {
    if (!is_in_discovery(entity.kind)) continue;
    json.raw(entity.key, component(device, bridge, description, entity));
  }
  return close_payload(device, bridge, description, json);
}

namespace {

bool has_actions(const Description& description) {
  return std::any_of(description.entities.begin(), description.entities.end(),
                     [](const Entity& e) { return e.kind == EntityKind::Action; });
}

bool has_radio(const Description& description) {
  return std::any_of(description.entities.begin(), description.entities.end(),
                     [](const Entity& e) { return is_radio(e.kind); });
}

std::string radio_topic(const Mac& device) { return "espnow2mqtt/" + mac_text(device) + "/radio"; }

Message radio_message(const Mac& device, const BridgeId& bridge, const Description& description) {
  JsonObject radios;
  for (const Entity& entity : description.entities) {
    if (is_radio(entity.kind)) radios.raw(entity.key, component(device, bridge, description, entity));
  }
  return {radio_topic(device), radios.str()};
}

}  // namespace

Message actions_message(const Mac& device, const Description& description) {
  const std::string topic = "espnow2mqtt/" + mac_text(device) + "/actions";
  if (!has_actions(description)) return {topic, ""};
  JsonObject actions;
  for (const Entity& entity : description.entities) {
    if (entity.kind != EntityKind::Action) continue;
    JsonObject values;
    for (const std::string& option : entity.options) {
      const size_t colon = option.find(':');
      values.string(option.substr(0, colon), option.substr(colon + 1));
    }
    actions.raw(entity.key, values.str());
  }
  return {topic, actions.str()};
}

Message watch_message(const Mac& device, const std::vector<std::string>& paths) {
  return {"espnow2mqtt/" + mac_text(device) + "/watch", paths.empty() ? "" : string_array(paths)};
}

Message bridge_discovery(const BridgeId& bridge, bool has_led, bool has_temperature) {
  const std::string id = bridge_id(bridge.mac);
  auto component = [&](const char* platform, const char* key, const char* name) {
    return JsonObject()
        .string("platform", platform)
        .string("name", name)
        .string("unique_id", id + "_" + key);
  };
  // Without a state topic Home Assistant shows and records the text that the
  // user typed, so the pairing code has one too.
  auto from_state = [&](JsonObject c, const std::string& key) {
    return c.string("state_topic", bridge.topic(kStatePart))
        .string("value_template", "{{ value_json['" + key + "'] }}")
        .string("availability_topic", bridge.topic(kAvailabilityPart));
  };
  JsonObject components =
      JsonObject()
          .raw("connectivity", component("binary_sensor", "connectivity", "Connection")
                                   .string("state_topic", bridge.topic(kAvailabilityPart))
                                   .string("payload_on", "online")
                                   .string("payload_off", "offline")
                                   .string("device_class", "connectivity")
                                   .string("entity_category", "diagnostic")
                                   .str())
          .raw("permit_join",
               from_state(component("switch", "permit_join", "Pair new devices"), "permit_join")
                   .string("command_topic", bridge.topic(kPermitJoinPart))
                   .str())
          .raw("pairing_code",
               from_state(component("text", "pairing_code", "Pairing code"), "pairing_code")
                   .string("command_topic", bridge.topic(kPairingCodePart))
                   .string("mode", "password")
                   .raw("max", std::to_string(kMaxPairingCode))
                   .string("entity_category", "config")
                   .str())
          .raw("last_pairing",
               from_state(component("sensor", "last_pairing", "Last pairing result"), "last_pairing")
                   .string("entity_category", "diagnostic")
                   .str())
          .raw("backup", from_state(component("sensor", "backup", "Backup"), "backup")
                             .string("entity_category", "diagnostic")
                             .str())
          // Only a platform removes the switch of a bridge that had an LED before
          .raw("led", has_led ? from_state(component("switch", "led", "LED"), "led")
                                    .string("command_topic", bridge.topic(kLedPart))
                                    .string("icon", "mdi:led-outline")
                                    .string("entity_category", "config")
                                    .str()
                              : JsonObject().string("platform", "switch").str())
          // A health message without a value makes it unknown
          .raw("temperature",
               has_temperature
                   ? component("sensor", "temperature", "Chip temperature")
                         .string("state_topic", bridge.topic(kHealthPart))
                         .string("value_template", "{{ value_json.get('temperature') }}")
                         .string("availability_topic", bridge.topic(kAvailabilityPart))
                         .string("unit_of_measurement", "°C")
                         .string("device_class", "temperature")
                         .string("state_class", "measurement")
                         .string("entity_category", "diagnostic")
                         .raw("enabled_by_default", "false")
                         .str()
                   : JsonObject().string("platform", "sensor").str());
  // With this, Home Assistant shows one device for the bridge's MQTT and its
  // ESPHome API.
  char mac[18];
  std::snprintf(mac, sizeof mac, "%02x:%02x:%02x:%02x:%02x:%02x", bridge.mac[0], bridge.mac[1],
                bridge.mac[2], bridge.mac[3], bridge.mac[4], bridge.mac[5]);
  // Two bridges with one title would be hard to tell apart.
  std::string title = "ESP-NOW Bridge";
  if (bridge.name != kDefaultBridgeName) title += " " + bridge.name;
  const std::string connections = "[" + string_array({"mac", mac}) + "]";
  return {bridge_discovery_topic(bridge.mac), JsonObject()
                                .raw("device", JsonObject()
                                                   .raw("identifiers", string_array({id}))
                                                   .raw("connections", connections)
                                                   .string("name", title)
                                                   .string("model", "espnow2mqtt")
                                                   .string("sw_version", kLibraryVersion)
                                                   .str())
                                .raw("origin", origin_info())
                                .raw("components", components.str())
                                .str()};
}

std::vector<Message> device_discovery(const Mac& device, const BridgeId& bridge,
                                      const Description& description, const Description* previous) {
  const std::string topic = discovery_topic(device);
  std::vector<Message> messages;
  if (previous && (loses_updates(description, *previous) ||
                   !std::all_of(previous->entities.begin(), previous->entities.end(),
                                [&](const Entity& e) { return has_component(description, e); }))) {
    messages.push_back({topic, removal_payload(device, bridge, description, *previous)});
  }
  messages.push_back({topic, discovery_payload(device, bridge, description)});
  if (has_actions(description)) messages.push_back(actions_message(device, description));
  if (has_radio(description)) messages.push_back(radio_message(device, bridge, description));
  return messages;
}

Result<std::vector<Message>> report_messages(const Mac& device, const Description& description,
                                             const Report& report) {
  std::vector<Message> messages;
  std::vector<Message> events;
  for (const ReportItem& item : report.items) {
    if (Result<void> checked = check_item(description, item); !checked) return checked.error();
    const Entity& entity = *find_entity(description, item.entity_id);
    const Feed feed = platform(entity.kind).feed;
    if (entity.kind == EntityKind::InfraredReceiver) {
      if (std::get<Part>(item.value).count > 1) continue;  // the rest is still on its way
      const std::optional<Signal> signal = signal_of(item.value);
      if (!signal) return Error::BadValue;
      events.push_back({event_topic(device, entity.key), signal_text(*signal)});
      continue;
    }
    if (entity.kind == EntityKind::RadioReceiver) {
      if (std::get<Part>(item.value).count > 1) continue;
      const std::optional<RadioSignal> signal = radio_signal_of(item.value);
      if (!signal) return Error::BadValue;
      events.push_back({event_topic(device, entity.key), radio_text(*signal)});
      continue;
    }
    if (entity.kind == EntityKind::AlarmPanel && std::holds_alternative<std::string>(item.value)) {
      return Error::BadValue;  // a command, maybe with a code in it
    }
    std::string text = state_text(entity, item.value);
    if (feed == Feed::State || feed == Feed::Other) {
      messages.push_back({state_topic(device, entity.key), std::move(text),
                          is_retained(description, entity), true});
    } else if (feed == Feed::Event && !std::holds_alternative<Unknown>(item.value)) {
      const char* key = entity.kind == EntityKind::Tag ? "tag" : "event_type";
      events.push_back({event_topic(device, entity.key), JsonObject().string(key, text).str()});
    }
  }
  messages.insert(messages.end(), events.begin(), events.end());
  return messages;
}

std::vector<Message> state_removals(const Mac& device, const Description& previous,
                                    const Description* next) {
  std::vector<Message> messages;
  for (const Entity& old : previous.entities) {
    if (!is_retained(previous, old)) continue;
    const bool stays = next && std::any_of(next->entities.begin(), next->entities.end(),
                                           [&](const Entity& e) {
                                             return e.key == old.key && e.kind == old.kind &&
                                                    is_retained(*next, e);
                                           });
    if (!stays) messages.push_back({state_topic(device, old.key), ""});
  }
  if (!previous.product.empty() && (!next || next->product.empty())) {
    messages.push_back({update_topic(device), ""});
  }
  if (has_actions(previous) && (!next || !has_actions(*next))) {
    messages.push_back(actions_message(device, Description{}));
  }
  if (has_radio(previous) && (!next || !has_radio(*next))) {
    messages.push_back({radio_topic(device), ""});
  }
  return messages;
}

std::optional<CommandTarget> parse_command_topic(std::string_view topic) {
  constexpr std::string_view kPrefix = "espnow2mqtt/";
  constexpr std::string_view kSet = "/set/";
  constexpr size_t kMacDigits = 12;
  constexpr size_t kKeyStart = kPrefix.size() + kMacDigits + kSet.size();
  if (topic.substr(0, kPrefix.size()) != kPrefix || topic.size() <= kKeyStart) return std::nullopt;
  const std::string_view digits = topic.substr(kPrefix.size(), kMacDigits);
  if (topic.substr(kPrefix.size() + kMacDigits, kSet.size()) != kSet) return std::nullopt;

  CommandTarget target{{}, topic.substr(kKeyStart)};
  for (size_t i = 0; i < target.device.size(); ++i) {
    const char* start = digits.data() + 2 * i;
    std::from_chars_result parsed = std::from_chars(start, start + 2, target.device[i], 16);
    if (parsed.ec != std::errc() || parsed.ptr != start + 2) return std::nullopt;
  }
  return target;
}

std::string command_filter(const Mac& device) { return command_topic(device, "+"); }

std::vector<std::string> command_topics(const Mac& device, const Description& description) {
  std::vector<std::string> topics = {command_topic(device, kForgetKey)};
  for (const Entity& entity : description.entities) {
    if (platform(entity.kind).command) topics.push_back(command_topic(device, entity.key));
  }
  if (!description.product.empty()) topics.push_back(command_topic(device, kUpdateKey));
  return topics;
}

namespace {

struct Word {
  EntityKind kind;
  std::string_view word;
  Attr attr;
  float value;
};

constexpr Word kWords[] = {
    {EntityKind::Light, "ON", Attr::On, 1},
    {EntityKind::Light, "OFF", Attr::On, 0},
    {EntityKind::Siren, "ON", Attr::On, 1},
    {EntityKind::Siren, "OFF", Attr::On, 0},
    {EntityKind::Humidifier, "ON", Attr::On, 1},
    {EntityKind::Humidifier, "OFF", Attr::On, 0},
    {EntityKind::WaterHeater, "ON", Attr::On, 1},
    {EntityKind::WaterHeater, "OFF", Attr::On, 0},
    {EntityKind::Fan, "ON", Attr::On, 1},
    {EntityKind::Fan, "OFF", Attr::On, 0},
    {EntityKind::Cover, "OPEN", Attr::Position, 100},
    {EntityKind::Cover, "CLOSE", Attr::Position, 0},
    {EntityKind::Cover, "STOP", Attr::Motion, 0},
    {EntityKind::Valve, "OPEN", Attr::Position, 100},
    {EntityKind::Valve, "CLOSE", Attr::Position, 0},
    {EntityKind::Valve, "STOP", Attr::Motion, 0},
    {EntityKind::Lock, "LOCK", Attr::Lock, static_cast<float>(LockState::Locked)},
    {EntityKind::Lock, "UNLOCK", Attr::Lock, static_cast<float>(LockState::Unlocked)},
    {EntityKind::Lock, "OPEN", Attr::Latch, 1},
};

std::optional<float> parse_number(std::string_view text) {
  float value = 0;
  const char* end = text.data() + text.size();
  const std::from_chars_result parsed = std::from_chars(text.data(), end, value);
  if (parsed.ec != std::errc() || parsed.ptr != end || !std::isfinite(value)) return std::nullopt;
  return value;
}

// The value after the = for one attribute.
std::optional<float> parse_attribute(const Entity& entity, const AttrRule& rule,
                                     std::string_view text) {
  const AttrSpec* spec = find_spec(entity, rule.attr);
  // Its hint says that a light has this one
  const bool can_flash = rule.attr == Attr::Flash && (entity.hints & kHintFlash);
  if ((!spec && !can_flash) || !rule.in_command) return std::nullopt;
  if (rule.type == AttrType::Flag) {
    if (text != "ON" && text != "OFF") return std::nullopt;
    return text == "ON" ? 1.0f : 0.0f;
  }
  if (rule.type == AttrType::Name) {
    // Only a direction. The other names are states, not commands.
    for (uint32_t i = 0; rule.attr == Attr::Direction && i < rule.max; ++i) {
      if (text == rule.names[i]) return static_cast<float>(i);
    }
    return std::nullopt;
  }
  if (rule.type == AttrType::Option) {
    const auto found = std::find(spec->options.begin(), spec->options.end(), text);
    if (found != spec->options.end()) return static_cast<float>(found - spec->options.begin());
    const bool none = rule.attr == Attr::Preset && text == "none";
    return none ? std::optional<float>(kNoOption) : std::nullopt;
  }
  if (rule.attr == Attr::Color) {
    uint32_t color = 0;
    const char* end = text.data() + text.size();
    const std::from_chars_result parsed = std::from_chars(text.data(), end, color, 16);
    if (text.size() != 6 || parsed.ec != std::errc() || parsed.ptr != end) return std::nullopt;
    return static_cast<float>(color);
  }
  const std::optional<float> value = parse_number(text);
  if (!value) return std::nullopt;
  switch (rule.attr) {
    case Attr::ColorTemp:  // Home Assistant rounds, which can take it over the edge
      return std::clamp(std::round(*value), std::ceil(entity.range->min),
                        std::floor(entity.range->max));
    case Attr::TargetTemperature:
    case Attr::TargetLow:
    case Attr::TargetHigh:
      if (*value < entity.range->min || *value > entity.range->max) return std::nullopt;
      return value;
    case Attr::Speed:
      if (*value > entity.range->max) return std::nullopt;
      return value;
    case Attr::Transition:
      if (*value < 0) return std::nullopt;
      return value;
    default:
      return std::round(*value);
  }
}

// Words and name=value pairs with commas between them. An option takes the rest of the
// text, because it can have commas itself.
Result<Value> parse_attributes(const Entity& entity, std::string_view text) {
  Attributes out;
  if (is_robot(entity.kind)) {
    if (const std::optional<float> task = find_task(entity, text)) {
      return Value(Attributes{{Attr::Task, *task}});
    }
    const std::optional<float> speed =
        parse_attribute(entity, *find_rule(EntityKind::Vacuum, Attr::FanMode), text);
    return speed ? Result<Value>(Value(Attributes{{Attr::FanMode, *speed}})) : Error::BadValue;
  }
  while (true) {
    const size_t equals = text.find('=');
    size_t comma = text.find(',');
    if (equals < comma) {
      const AttrRule* rule = find_rule(entity.kind, text.substr(0, equals));
      if (!rule) return Error::BadValue;
      if (rule->type == AttrType::Option) comma = text.npos;
      const size_t size = comma == text.npos ? text.npos : comma - equals - 1;
      const std::optional<float> value =
          parse_attribute(entity, *rule, text.substr(equals + 1, size));
      if (!value) return Error::BadValue;
      out.set(rule->attr, *value);
    } else {
      const std::string_view word = text.substr(0, comma);
      const auto found = std::find_if(std::begin(kWords), std::end(kWords), [&](const Word& w) {
        return w.kind == entity.kind && w.word == word;
      });
      if (found == std::end(kWords)) return Error::BadValue;
      const bool optional = found->attr == Attr::Motion || found->attr == Attr::Latch ||
                            entity.kind == EntityKind::WaterHeater;
      if (optional && !find_spec(entity, found->attr)) return Error::BadValue;
      out.set(found->attr, found->value);
    }
    if (comma == text.npos) break;
    text.remove_prefix(comma + 1);
  }
  // A fan that gets a speed or a preset starts, and the speed 0 stops it.
  if (entity.kind == EntityKind::Fan && out.get(Attr::Speed) == 0.0f) {
    out = Attributes{{Attr::On, 0}};
  } else if (out.has(Attr::Speed) || (entity.kind == EntityKind::Fan && out.has(Attr::Preset))) {
    out.set(Attr::On, 1);
  }
  if (Result<void> checked = check_attributes(entity, out); !checked) return checked.error();
  return Value(std::move(out));
}

}  // namespace

Result<Value> parse_command(const Entity& entity, std::string_view payload) {
  if (has_attributes(entity.kind)) return parse_attributes(entity, payload);
  if (entity.kind == EntityKind::Text) {
    if (payload.size() > kMaxString) return Error::BadString;
    return Value(std::string(payload));
  }
  if (is_date_or_time(entity.kind)) {
    std::optional<std::string> text = date_time_text(entity.kind, payload);
    return text ? Result<Value>(Value(std::move(*text))) : Error::BadValue;
  }
  if (entity.kind == EntityKind::InfraredEmitter) return parse_signal(payload);
  if (entity.kind == EntityKind::RadioTransmitter) return parse_radio_signal(payload);
  if (entity.kind == EntityKind::Notify) {
    if (payload.empty()) return Error::BadValue;
    payload = cut(payload, kMaxContent);  // the start of a long message is better than nothing
    return Value(Part{0, 1, Bytes(payload.begin(), payload.end())});
  }
  if (entity.kind == EntityKind::Action) {
    // Half of the values are worse than none, so a long one is refused and not cut
    if (payload.size() > kMaxContent) return Error::TooLarge;
    Result<ActionValues> values = parse_action_values(payload);
    if (!values) return values.error();
    if (Result<void> checked = check_action_values(entity.options, *values); !checked) return checked.error();
    return Value(Part{0, 1, Bytes(payload.begin(), payload.end())});
  }
  if (entity.kind == EntityKind::AlarmPanel) {
    if (Result<void> checked = check_alarm_command(entity, payload); !checked) return checked.error();
    return Value(std::string(payload));
  }
  if (entity.kind == EntityKind::Button && payload == "PRESS") return Value(true);
  if (entity.kind == EntityKind::Switch && payload == "ON") return Value(true);
  if (entity.kind == EntityKind::Switch && payload == "OFF") return Value(false);
  if (entity.kind == EntityKind::Select) {
    auto found = std::find(entity.options.begin(), entity.options.end(), payload);
    if (found == entity.options.end()) return Error::BadValue;
    return Value(EnumIndex{static_cast<uint8_t>(found - entity.options.begin())});
  }
  if (entity.kind == EntityKind::Number) {
    float value = 0;
    const char* end = payload.data() + payload.size();
    std::from_chars_result parsed = std::from_chars(payload.data(), end, value);
    const bool in_range = value >= entity.range->min && value <= entity.range->max;
    if (parsed.ec == std::errc() && parsed.ptr == end && std::isfinite(value) && in_range) {
      return Value(value);
    }
  }
  return Error::BadValue;
}

Message call_message(const Mac& device, const Call& call) {
  return {"espnow2mqtt/" + mac_text(device) + "/call", JsonObject()
                                                           .string("action", call.action)
                                                           .string("entity_id", call.entity_id)
                                                           .string("data", call.data)
                                                           .str()};
}

Result<Message> picture_message(const Mac& device, const Description& description, const Piece& piece) {
  const Entity* entity = find_entity(description, piece.entity_id);
  if (!entity) return Error::UnknownEntity;
  if (entity->kind != EntityKind::Picture) return Error::BadValue;
  Writer w(kMaxSealedPayload);
  w.u32(piece.crc);
  w.u32(piece.size);
  w.u32(piece.offset);
  w.bytes(piece.data);
  Result<Bytes> payload = std::move(w).finish();
  if (!payload) return payload.error();
  return Message{"espnow2mqtt/" + mac_text(device) + "/picture/" + entity->key,
                 std::string(payload->begin(), payload->end())};
}

std::string update_topic(const Mac& device) { return "espnow2mqtt/" + mac_text(device) + "/update"; }

// Home Assistant shows 255 bytes of it, and refuses the message if it has a key of our own. So
// the warning comes first, and the integration takes what is behind it.
static std::string update_summary(const UpdateStatus& status) {
  if (!status.risky) return status.note;
  return "<ha-alert alert-type='warning'>An ESP8266 can't go back to its old firmware. If the new "
         "one doesn't work or the power fails now, only a USB cable helps.</ha-alert>" +
         status.note;
}

Message update_message(const Mac& device, const UpdateStatus& status) {
  return {update_topic(device),
          JsonObject()
              .string("title", status.product)
              .string("installed_version", status.installed)
              .string("latest_version", status.latest)
              .raw("in_progress", status.in_progress ? "true" : "false")
              .raw("update_percentage", status.percent ? std::to_string(*status.percent) : "null")
              .string("release_summary", update_summary(status))
              .str()};
}

Message download_message(const Mac& device, const DownloadReport& report,
                         const Delivery& delivery) {
  JsonObject json;
  json.raw("storing_ms", std::to_string(report.storing_ms))
      .raw("waiting_ms", std::to_string(report.waiting_ms))
      .raw("lost", std::to_string(report.lost));
  if (delivery.size > 0) {
    json.raw("size", std::to_string(delivery.size))
        .raw("long_fast", std::to_string(delivery.answers[kLongChunks | kFastRate]))
        .raw("long", std::to_string(delivery.answers[kLongChunks]))
        .raw("fast", std::to_string(delivery.answers[kFastRate]))
        .raw("normal", std::to_string(delivery.answers[0]))
        .raw("again", std::to_string(delivery.again))
        .raw("relayed", std::to_string(delivery.relayed));
  }
  const auto& [mbit_1, mbit_5, mbit_11] = delivery.packets;
  if (const uint32_t all = mbit_1 + mbit_5 + mbit_11 + delivery.unconfirmed; all > 0) {
    json.raw("mbit_11", std::to_string(mbit_11))
        .raw("mbit_5", std::to_string(mbit_5))
        .raw("mbit_1", std::to_string(mbit_1))
        .raw("unconfirmed", std::to_string(delivery.unconfirmed))
        .raw("packet_us", std::to_string(delivery.radio_us / all));
  }
  return {"espnow2mqtt/" + mac_text(device) + "/download", json.str()};
}

const char* start_name(StartReason start) {
  switch (start) {
    case StartReason::None:
      return nullptr;
    case StartReason::Power:
      return "power";
    case StartReason::Reset:
      return "reset";
    case StartReason::Restart:
      return "restart";
    case StartReason::Crash:
      return "crash";
    case StartReason::Watchdog:
      return "watchdog";
    case StartReason::Brownout:
      return "brownout";
    case StartReason::Other:
      break;
  }
  return "other";
}

const char* description_problem(Error error) {
  switch (error) {
    // A device checks its own description, so these come from one that is newer than the bridge
    case Error::BadAttribute:
    case Error::Unsupported:
    case Error::TrailingBytes:
      return "it has something that this version of the bridge doesn't know, update the bridge";
    default:
      return error_text(error);
  }
}

Message diagnostics_message(const Mac& device, int rssi, std::optional<unsigned> loss_percent,
                            const Route& route, bool awake, const Wake& wake, StartReason start,
                            std::optional<Error> cant_show) {
  JsonObject json;
  json.raw("rssi", std::to_string(rssi))
      .raw("loss", loss_percent ? std::to_string(*loss_percent) : "null")
      .string("route", route.name);
  if (route.relay) {
    json.string("relay", mac_text(*route.relay));
    json.raw("relays", std::to_string(route.relays));
    if (route.first_relay) json.string("first_relay", mac_text(*route.first_relay));
  }
  if (route.relay_rssi) {
    // Up to 0.28.1, relay_rssi was from the last one of two relays
    json.raw(route.relays == 2 ? "first_relay_rssi" : "relay_rssi", std::to_string(*route.relay_rssi));
  }
  if (route.is_relay) json.raw("is_relay", "true");
  if (route.long_range) json.raw("long_range", "true");
  if (route.choice_failed) json.raw("choice_failed", "true");
  if (cant_show) json.string("problem", description_problem(*cant_show));
  if (awake) json.raw("awake", "true");
  if (wake.awake_ms) json.raw("awake_ms", std::to_string(*wake.awake_ms));
  if (wake.every_s) json.raw("wakes_every_s", std::to_string(*wake.every_s));
  if (wake.total) {
    json.raw("wakes", std::to_string(wake.total->count));
    json.raw("wakes_awake_ms", std::to_string(wake.total->awake_ms));
  }
  if (const char* name = start_name(start)) json.string("start", name);
  return {diagnostics_topic(device), json.str()};
}

namespace {

const char* level_name(LogLevel level) {
  switch (level) {
    case LogLevel::Error:
      return "error";
    case LogLevel::Warning:
      return "warning";
    case LogLevel::Info:
      return "info";
    case LogLevel::Debug:
      break;
  }
  return "debug";
}

// The bytes of the UTF-8 character at the start of text, or 0 if there is none
size_t utf8_size(std::string_view text) {
  const auto byte = [&](size_t i) { return static_cast<uint8_t>(text[i]); };
  const auto follows = [&](size_t i, uint8_t low = 0x80, uint8_t high = 0xBF) {
    return i < text.size() && byte(i) >= low && byte(i) <= high;
  };
  const uint8_t first = byte(0);
  if (first < 0x80) return 1;
  if (first >= 0xC2 && first <= 0xDF) return follows(1) ? 2 : 0;
  if (first >= 0xE0 && first <= 0xEF) {
    // Not a longer form of a shorter one, and not half of a UTF-16 pair
    const bool second = follows(1, first == 0xE0 ? 0xA0 : 0x80, first == 0xED ? 0x9F : 0xBF);
    return second && follows(2) ? 3 : 0;
  }
  if (first >= 0xF0 && first <= 0xF4) {
    const bool second = follows(1, first == 0xF0 ? 0x90 : 0x80, first == 0xF4 ? 0x8F : 0xBF);
    return second && follows(2) && follows(3) ? 4 : 0;
  }
  return 0;
}

// Home Assistant drops a whole message with one wrong byte, and a color code of a terminal
// says nothing on a page
std::string printable(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  while (!text.empty()) {
    const size_t size = utf8_size(text);
    const bool control = static_cast<uint8_t>(text[0]) < 0x20 || text[0] == 0x7F;
    if (size && !control) out.append(text.substr(0, size));
    text.remove_prefix(std::max<size_t>(size, 1));
  }
  return out;
}

}  // namespace

Message log_message(const Mac& device, const LogLine& line) {
  JsonObject json;
  json.string("level", level_name(line.level)).string("text", printable(line.text));
  return {"espnow2mqtt/" + mac_text(device) + "/log", json.str()};
}

Message place_message(const Mac& device, const std::optional<Message>& diagnostics, size_t asked,
                      size_t answers, unsigned per_second, bool is_chosen,
                      const std::optional<Mac>& radio) {
  JsonObject json;
  json.raw("diagnostics", diagnostics ? diagnostics->payload : "null")
      .raw("asked", std::to_string(asked))
      .raw("answers", std::to_string(answers))
      .raw("per_second", std::to_string(per_second))
      .raw("fastest", std::to_string(kPlaceFastest));
  if (!is_chosen) {
    json.raw("way", "null");
  } else if (radio) {
    json.string("way", *radio == device ? "direct" : mac_text(*radio));
  } else {
    json.string("way", "auto");
  }
  return {"espnow2mqtt/" + mac_text(device) + "/place", json.str()};
}

static std::string numbers(const std::vector<uint8_t>& list) {
  std::string json = "[";
  for (const uint8_t number : list) {
    if (json.size() > 1) json += ',';
    json += std::to_string(number);
  }
  return json + ']';
}

Message bridge_state_message(const BridgeId& bridge, const BridgeStatus& status) {
  JsonObject json;
  json.string("permit_join", status.permit_join ? "ON" : "OFF")
      .string("pairing_code", status.has_code ? "set" : "")
      .string("last_pairing", status.last_pairing.text)
      .string("pairing_result", status.last_pairing.result)
      .string("pairing_device", status.last_pairing.device)
      .string("pairing_error", status.last_pairing.error)
      .string("backup", status.backup)
      .string("backup_state", status.backup_state);
  if (status.led) {
    json.string("led", status.led->on ? "ON" : "OFF");
    if (status.led->pin) {
      json.raw("led_pin", std::to_string(*status.led->pin))
          .raw("led_inverted", status.led->inverted ? "true" : "false");
      if (status.led->color) json.raw("led_color", "true");
    }
  }
  if (status.antenna != BridgeAntenna{}) {
    json.raw("antenna_low", numbers(status.antenna.low)).raw("antenna_high", numbers(status.antenna.high));
  }
  return {bridge.topic(kStatePart), json.str()};
}

Message health_message(const BridgeId& bridge, const BridgeHealth& health) {
  JsonObject json;
  json.string("version", kLibraryVersion)
      .string("mac", mac_text(bridge.mac))
      .raw("uptime", std::to_string(health.uptime_s))
      .raw("boots", std::to_string(health.boots));
  if (health.wifi_rssi) json.raw("wifi_rssi", std::to_string(*health.wifi_rssi));
  json.raw("channel", std::to_string(health.channel))
      .raw("free_heap", std::to_string(health.free_heap))
      .raw("devices", std::to_string(health.devices))
      .raw("max_devices", std::to_string(kMaxDevices))
      .raw("max_links", std::to_string(kMaxLinks))
      .raw("links_version", std::to_string(kLinksVersion))
      .raw("connections", "true")
      .raw("moves", "true");
  if (health.temperature) json.raw("temperature", std::to_string(*health.temperature));
  if (health.low_power) json.raw("low_power", "true");
  if (health.long_range) json.raw("long_range", *health.long_range ? "true" : "false");
  if (health.max_channel) json.raw("max_channel", std::to_string(*health.max_channel));
  return {bridge.topic(kHealthPart), json.str()};
}

std::string usb_info(const BridgeId& bridge, const UsbInfo& info) {
  JsonObject json;
  json.string("mac", mac_text(bridge.mac))
      .string("name", bridge.name)
      .string("availability_topic", bridge.topic(kAvailabilityPart))
      .string("version", info.version.empty() ? kLibraryVersion : info.version)
      .string("chip", info.chip)
      .raw("channel", std::to_string(info.channel))
      .raw("works", info.works ? "true" : "false");
  if (!info.manifest.empty()) json.string("manifest", info.manifest);
  return json.str();
}

}  // namespace e2m

#endif
