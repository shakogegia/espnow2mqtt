#pragma once

#include "esphome/core/defines.h"

#if defined(USE_ESP32) || defined(USE_ESP8266) || defined(USE_HOST)

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>

#include "esphome/core/entity_base.h"
#include "esphome/core/string_ref.h"
#include "espnow2mqtt/description.h"

namespace esphome::espnow2mqtt_device {

inline std::string_view view(const StringRef &text) { return {text.c_str(), text.size()}; }

/// As much of a text as a packet can take, without half a character at the end
inline std::string cut(std::string_view text) {
  size_t size = std::min(text.size(), e2m::kMaxString);
  while (size < text.size() && size > 0 && (static_cast<uint8_t>(text[size]) & 0xC0) == 0x80)
    --size;
  return std::string(text.substr(0, size));
}

inline std::optional<std::string> unless_empty(std::string_view text) {
  if (text.empty())
    return std::nullopt;
  return cut(text);
}

/// With the name of its sub-device in front, because the bridge has one device for all of them, and several rooms can
/// have a "Temperature"
inline std::string full_name(const EntityBase *entity) {
  char buffer[ENTITY_NAME_BUF_SIZE];
  const std::string_view name{buffer, entity->write_name_to(buffer, sizeof buffer)};
#ifdef USE_DEVICES
  if (Device *device = entity->get_device(); device != nullptr && entity->has_own_name())
    return cut(std::string(device->get_name()).append(" ").append(name));
#endif
  return cut(name);
}

inline e2m::Entity describe(e2m::EntityKind kind, const char *key, const EntityBase *entity) {
  e2m::Entity described;
  described.kind = kind;
  described.key = key;
  described.name = full_name(entity);
  char device_class[MAX_DEVICE_CLASS_LENGTH];
  described.device_class = unless_empty(entity->get_device_class_to(device_class));
  char icon[MAX_ICON_LENGTH];
  described.icon = unless_empty(entity->get_icon_to(icon));
  if (entity->is_disabled_by_default())
    described.hints |= e2m::kHintDisabled;
  switch (entity->get_entity_category()) {
    case ENTITY_CATEGORY_CONFIG:
      described.entity_category = "config";
      break;
    case ENTITY_CATEGORY_DIAGNOSTIC:
      described.entity_category = "diagnostic";
      break;
    default:
      break;
  }
  return described;
}

/// A binary sensor doesn't tell its usual callbacks about its first state, nor that it became unknown
template<typename E, typename F> void on_change(E *entity, F callback) {
  auto changed = [callback](const auto &...) { callback(); };
  if constexpr (requires { entity->add_full_state_callback(changed); }) {
    entity->add_full_state_callback(changed);
  } else {
    entity->add_on_state_callback(changed);
  }
}

}  // namespace esphome::espnow2mqtt_device

#endif  // USE_ESP32 || USE_ESP8266 || USE_HOST
