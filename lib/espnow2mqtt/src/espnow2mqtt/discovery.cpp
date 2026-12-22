#include "espnow2mqtt/discovery.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <iterator>

namespace e2m {
namespace {

enum class Feed : uint8_t { None, State, Event };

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
};

constexpr bool rows_follow_kind_values() {
  for (size_t i = 0; i < std::size(kPlatforms); ++i) {
    if (static_cast<size_t>(kPlatforms[i].kind) != i + 1) return false;
  }
  return true;
}
static_assert(rows_follow_kind_values());

const Platform& platform(EntityKind kind) { return kPlatforms[static_cast<size_t>(kind) - 1]; }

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

class JsonObject {
 public:
  JsonObject& raw(std::string_view key, std::string_view json) {
    if (!body_.empty()) body_ += ',';
    body_ += quote(key);
    body_ += ':';
    body_ += json;
    return *this;
  }

  JsonObject& string(std::string_view key, std::string_view value) { return raw(key, quote(value)); }

  bool empty() const { return body_.empty(); }
  std::string str() const { return "{" + body_ + "}"; }

 private:
  std::string body_;
};

std::string component(const Mac& device, const Description& description, const Entity& entity) {
  const Platform& p = platform(entity.kind);
  JsonObject c;
  c.string("platform", p.name)
      .string("name", entity.name)
      .string("unique_id", device_id(device) + "_" + entity.key);
  switch (p.feed) {
    case Feed::State:
      c.string("state_topic", state_topic(device))
          .string("value_template", "{{ value_json['" + entity.key + "'] }}");
      break;
    case Feed::Event:
      c.string("state_topic", event_topic(device, entity.key))
          .raw("event_types", string_array(entity.options));
      break;
    case Feed::None:
      break;
  }
  if (p.command) c.string("command_topic", command_topic(device, entity.key));
  if (p.options) c.raw("options", string_array(entity.options));
  if (p.range && entity.range) {
    c.raw("min", number(entity.range->min))
        .raw("max", number(entity.range->max))
        .raw("step", number(entity.range->step));
  }
  for (const OptionalField& field : kOptionalFields) {
    if (entity.*field.member) c.string(field.key, *(entity.*field.member));
  }
  if (p.expires && description.expire_after_s > 0) {
    c.raw("expire_after", std::to_string(description.expire_after_s));
  }
  return c.str();
}

const Entity* find_entity(const Description& description, uint8_t id) {
  for (const Entity& entity : description.entities) {
    if (entity.id == id) return &entity;
  }
  return nullptr;
}

// Home Assistant identifies a component by its key and its platform.
bool same_component(const Entity& a, const Entity& b) {
  return a.key == b.key && platform(a.kind).name == platform(b.kind).name;
}

bool has_component(const Description& description, const Entity& entity) {
  return std::any_of(description.entities.begin(), description.entities.end(),
                     [&](const Entity& e) { return same_component(e, entity); });
}

bool has_key(const Description& description, const std::string& key) {
  return std::any_of(description.entities.begin(), description.entities.end(),
                     [&](const Entity& e) { return e.key == key; });
}

std::string origin_info() {
  return JsonObject().string("name", "espnow2mqtt").string("sw_version", kLibraryVersion).str();
}

std::string payload_with(const Mac& device, const Mac& bridge, const Description& description,
                         const JsonObject& components) {
  return JsonObject()
      .raw("device", JsonObject()
                         .raw("identifiers", string_array({device_id(device)}))
                         .string("name", description.name)
                         .string("model", description.model)
                         .string("sw_version", description.sw_version)
                         .string("via_device", bridge_id(bridge))
                         .str())
      .raw("origin", origin_info())
      .string("availability_topic", kAvailabilityTopic)
      .raw("components", components.str())
      .str();
}

// A component with only a platform tells Home Assistant to remove it. One
// message can't remove a component and add its key on another platform, so that
// key's new component waits for the next message.
std::string removal_payload(const Mac& device, const Mac& bridge, const Description& description,
                            const Description& previous) {
  JsonObject components;
  for (const Entity& entity : description.entities) {
    if (has_key(previous, entity.key) && !has_component(previous, entity)) continue;
    components.raw(entity.key, component(device, description, entity));
  }
  for (const Entity& old : previous.entities) {
    if (has_component(description, old)) continue;
    components.raw(old.key, JsonObject().string("platform", platform(old.kind).name).str());
  }
  return payload_with(device, bridge, description, components);
}

std::string config_topic(const std::string& id) { return "homeassistant/device/" + id + "/config"; }

const std::string* option(const Entity& entity, const EnumIndex* choice) {
  if (!choice || choice->index >= entity.options.size()) return nullptr;
  return &entity.options[choice->index];
}

Result<std::string> state_value(const Entity& entity, const Value& value) {
  if (const bool* b = std::get_if<bool>(&value)) return quote(*b ? "ON" : "OFF");
  if (const int32_t* i = std::get_if<int32_t>(&value)) return std::to_string(*i);
  if (const float* f = std::get_if<float>(&value)) return number(*f);
  if (const std::string* s = std::get_if<std::string>(&value)) return quote(*s);
  if (const std::string* o = option(entity, std::get_if<EnumIndex>(&value))) return quote(*o);
  return Error::BadValue;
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

std::string state_topic(const Mac& device) { return "espnow2mqtt/" + mac_text(device) + "/state"; }

std::string event_topic(const Mac& device, std::string_view key) {
  return "espnow2mqtt/" + mac_text(device) + "/event/" + std::string(key);
}

std::string command_topic(const Mac& device, std::string_view key) {
  return "espnow2mqtt/" + mac_text(device) + "/set/" + std::string(key);
}

std::string discovery_payload(const Mac& device, const Mac& bridge,
                              const Description& description) {
  JsonObject components;
  for (const Entity& entity : description.entities) {
    components.raw(entity.key, component(device, description, entity));
  }
  return payload_with(device, bridge, description, components);
}

Message bridge_discovery(const Mac& bridge) {
  const std::string id = bridge_id(bridge);
  const std::string connectivity = JsonObject()
                                       .string("platform", "binary_sensor")
                                       .string("name", "Connectivity")
                                       .string("unique_id", id + "_connectivity")
                                       .string("state_topic", kAvailabilityTopic)
                                       .string("payload_on", "online")
                                       .string("payload_off", "offline")
                                       .string("device_class", "connectivity")
                                       .string("entity_category", "diagnostic")
                                       .str();
  return {config_topic(id),
          JsonObject()
              .raw("device", JsonObject()
                                 .raw("identifiers", string_array({id}))
                                 .string("name", "espnow2mqtt bridge")
                                 .str())
              .raw("origin", origin_info())
              .raw("components", JsonObject().raw("connectivity", connectivity).str())
              .str()};
}

std::vector<Message> device_discovery(const Mac& device, const Mac& bridge,
                                      const Description& description, const Description* previous) {
  const std::string topic = discovery_topic(device);
  std::vector<Message> messages;
  if (previous && !std::all_of(previous->entities.begin(), previous->entities.end(),
                               [&](const Entity& e) { return has_component(description, e); })) {
    messages.push_back({topic, removal_payload(device, bridge, description, *previous)});
  }
  messages.push_back({topic, discovery_payload(device, bridge, description)});
  return messages;
}

Result<std::vector<Message>> report_messages(const Mac& device, const Description& description,
                                             const Report& report) {
  JsonObject state;
  std::vector<Message> events;
  for (const ReportItem& item : report.items) {
    const Entity* entity = find_entity(description, item.entity_id);
    if (!entity) return Error::UnknownEntity;
    Feed feed = platform(entity->kind).feed;
    if (feed == Feed::None || std::holds_alternative<Unknown>(item.value)) continue;

    if (feed == Feed::Event) {
      const std::string* event_type = option(*entity, std::get_if<EnumIndex>(&item.value));
      if (!event_type) return Error::BadValue;
      events.push_back(
          {event_topic(device, entity->key), JsonObject().string("event_type", *event_type).str()});
      continue;
    }

    Result<std::string> value = state_value(*entity, item.value);
    if (!value) return value.error();
    state.raw(entity->key, *value);
  }

  std::vector<Message> messages;
  if (!state.empty()) messages.push_back({state_topic(device), state.str()});
  messages.insert(messages.end(), events.begin(), events.end());
  return messages;
}

}  // namespace e2m
