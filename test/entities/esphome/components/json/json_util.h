// Instead of ArduinoJson, because nothing here builds JSON
#pragma once

#include <functional>
#include <string>

struct JsonObject {
  struct Member {
    template<typename T> void operator=(const T &) {}
  };
  Member operator[](const char *) { return {}; }
};
inline const char *serialized(const char *json) { return json; }

namespace esphome::json {
inline std::string build_json(const std::function<void(JsonObject)> &) { return "{}"; }
}  // namespace esphome::json
