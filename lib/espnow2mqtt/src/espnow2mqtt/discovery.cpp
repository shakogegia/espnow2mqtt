#include "espnow2mqtt/discovery.h"

// An ESP8266 can only be a device. Its compiler lacks what the bridge needs.
#ifndef ESP8266

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <utility>

#include "espnow2mqtt/pairing.h"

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
  return platform(entity.kind).feed == Feed::State && !expires(description, entity);
}

std::string component(const Mac& device, const Description& description, const Entity& entity) {
  const Platform& p = platform(entity.kind);
  JsonObject c;
  c.string("platform", p.name)
      .string("name", entity.name)
      .string("unique_id", device_id(device) + "_" + entity.key);
  switch (p.feed) {
    case Feed::State:
      c.string("state_topic", state_topic(device, entity.key));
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
};

std::string library_component(const Mac& device, const LibraryEntity& entity) {
  JsonObject c;
  c.string("platform", entity.platform)
      .string("name", entity.name)
      .string("unique_id", device_id(device) + "_" + entity.key);
  if (entity.template_) {
    c.string("state_topic", diagnostics_topic(device)).string("value_template", entity.template_);
  } else {
    c.string("command_topic", command_topic(device, entity.key));
  }
  if (entity.unit) c.string("unit_of_measurement", entity.unit).string("state_class", "measurement");
  if (entity.device_class) c.string("device_class", entity.device_class);
  return c.string("entity_category", entity.category).str();
}

// Home Assistant identifies a component by its key and its platform.
bool same_component(const Entity& a, const Entity& b) {
  return a.key == b.key && platform(a.kind).name == platform(b.kind).name;
}

bool has_component(const Description& description, const Entity& entity) {
  return std::any_of(description.entities.begin(), description.entities.end(),
                     [&](const Entity& e) { return same_component(e, entity); });
}

bool loses_updates(const Description& description, const Description& previous) {
  return description.product.empty() && !previous.product.empty();
}

bool has_key(const Description& description, const std::string& key) {
  return std::any_of(description.entities.begin(), description.entities.end(),
                     [&](const Entity& e) { return e.key == key; });
}

std::string origin_info() {
  return JsonObject().string("name", "espnow2mqtt").string("sw_version", kLibraryVersion).str();
}

// Everything up to the components. A payload is up to 24 KB, a good part of the
// bridge's free RAM, so it gets one buffer that rarely has to grow.
JsonObject open_payload(const Mac& device, const BridgeId& bridge, const Description& description,
                        size_t components) {
  constexpr size_t kComponentSize = 350;
  JsonObject json;
  json.reserve((components + std::size(kLibraryEntities) + 1) * kComponentSize);
  json.open("device")
      .raw("identifiers", string_array({device_id(device)}))
      .string("name", description.name)
      .string("model", description.model)
      .string("sw_version", description.sw_version)
      .string("via_device", bridge_id(bridge.mac))
      .close()
      .raw("origin", origin_info())
      .string("availability_topic", bridge.topic(kAvailabilityPart))
      .open("components");
  return json;
}

std::string close_payload(const Mac& device, const Description& description, JsonObject& json) {
  for (const LibraryEntity& entity : kLibraryEntities) {
    json.raw(entity.key, library_component(device, entity));
  }
  if (!description.product.empty()) {
    json.raw(kUpdateKey, JsonObject()
                             .string("platform", "update")
                             .string("name", "Firmware")
                             .string("unique_id", device_id(device) + "_" + kUpdateKey)
                             .string("state_topic", update_topic(device))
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
// key's new component waits for the next message.
std::string removal_payload(const Mac& device, const BridgeId& bridge, const Description& description,
                            const Description& previous) {
  // A component with only a platform takes about a fifth of a whole one.
  JsonObject json = open_payload(device, bridge, description,
                                 description.entities.size() + previous.entities.size() / 5);
  for (const Entity& entity : description.entities) {
    if (has_key(previous, entity.key) && !has_component(previous, entity)) continue;
    json.raw(entity.key, component(device, description, entity));
  }
  for (const Entity& old : previous.entities) {
    if (has_component(description, old)) continue;
    json.raw(old.key, JsonObject().string("platform", platform(old.kind).name).str());
  }
  if (loses_updates(description, previous)) {
    json.raw(kUpdateKey, JsonObject().string("platform", "update").str());
  }
  return close_payload(device, description, json);
}

std::string config_topic(const std::string& id) { return "homeassistant/device/" + id + "/config"; }

std::string state_text(const Entity& entity, const Value& value) {
  if (const bool* b = std::get_if<bool>(&value)) return *b ? "ON" : "OFF";
  if (const int32_t* i = std::get_if<int32_t>(&value)) return std::to_string(*i);
  if (const std::string* s = std::get_if<std::string>(&value)) return *s;
  if (const EnumIndex* e = std::get_if<EnumIndex>(&value)) return entity.options[e->index];
  if (const float* f = std::get_if<float>(&value); f && std::isfinite(*f)) return number(*f);
  return "None";  // unknown, for every platform of Home Assistant that has a state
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

std::string command_topic(const Mac& device, std::string_view key) {
  return "espnow2mqtt/" + mac_text(device) + "/set/" + std::string(key);
}

std::string discovery_payload(const Mac& device, const BridgeId& bridge,
                              const Description& description) {
  JsonObject json = open_payload(device, bridge, description, description.entities.size());
  for (const Entity& entity : description.entities) {
    json.raw(entity.key, component(device, description, entity));
  }
  return close_payload(device, description, json);
}

Message watch_message(const Mac& device, const std::vector<std::string>& paths) {
  return {"espnow2mqtt/" + mac_text(device) + "/watch", paths.empty() ? "" : string_array(paths)};
}

Message bridge_discovery(const BridgeId& bridge) {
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
                             .str());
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
    std::string text = state_text(entity, item.value);
    if (feed == Feed::State) {
      messages.push_back({state_topic(device, entity.key), std::move(text),
                          is_retained(description, entity), true});
    } else if (feed == Feed::Event && !std::holds_alternative<Unknown>(item.value)) {
      events.push_back(
          {event_topic(device, entity.key), JsonObject().string("event_type", text).str()});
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

std::vector<std::string> command_topics(const Mac& device, const Description& description) {
  std::vector<std::string> topics = {command_topic(device, kForgetKey)};
  for (const Entity& entity : description.entities) {
    if (platform(entity.kind).command) topics.push_back(command_topic(device, entity.key));
  }
  if (!description.product.empty()) topics.push_back(command_topic(device, kUpdateKey));
  return topics;
}

Result<Value> parse_command(const Entity& entity, std::string_view payload) {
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

std::string update_topic(const Mac& device) { return "espnow2mqtt/" + mac_text(device) + "/update"; }

Message update_message(const Mac& device, const UpdateStatus& status) {
  return {update_topic(device),
          JsonObject()
              .string("installed_version", status.installed)
              .string("latest_version", status.latest)
              .raw("in_progress", status.in_progress ? "true" : "false")
              .raw("update_percentage", status.percent ? std::to_string(*status.percent) : "null")
              .string("release_summary", status.note)
              .str()};
}

Message diagnostics_message(const Mac& device, int rssi, unsigned loss_percent,
                            std::string_view route) {
  return {diagnostics_topic(device), JsonObject()
                                         .raw("rssi", std::to_string(rssi))
                                         .raw("loss", std::to_string(loss_percent))
                                         .string("route", route)
                                         .str()};
}

Message bridge_state_message(const BridgeId& bridge, const BridgeStatus& status) {
  return {bridge.topic(kStatePart), JsonObject()
                                 .string("permit_join", status.permit_join ? "ON" : "OFF")
                                 .string("pairing_code", status.has_code ? "set" : "")
                                 .string("last_pairing", status.last_pairing.text)
                                 .string("pairing_result", status.last_pairing.result)
                                 .string("pairing_device", status.last_pairing.device)
                                 .string("pairing_error", status.last_pairing.error)
                                 .string("backup", status.backup)
                                 .string("backup_state", status.backup_state)
                                 .str()};
}

Message health_message(const BridgeId& bridge, const BridgeHealth& health) {
  return {bridge.topic(kHealthPart), JsonObject()
                                         .string("version", kLibraryVersion)
                                         .string("mac", mac_text(bridge.mac))
                                         .raw("uptime", std::to_string(health.uptime_s))
                                         .raw("boots", std::to_string(health.boots))
                                         .raw("wifi_rssi", std::to_string(health.wifi_rssi))
                                         .raw("channel", std::to_string(health.channel))
                                         .raw("free_heap", std::to_string(health.free_heap))
                                         .raw("devices", std::to_string(health.devices))
                                         .raw("max_devices", std::to_string(kMaxDevices))
                                         .str()};
}

}  // namespace e2m

#endif
