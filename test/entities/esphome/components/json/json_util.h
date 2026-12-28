// Instead of ArduinoJson: an object of numbers and texts, which is all that the entities here build
#pragma once

#include <cstdio>
#include <functional>
#include <string>

struct JsonObject {
  struct Member {
    std::string *json;
    void operator=(float number) {
      char text[32];
      snprintf(text, sizeof(text), "%g", number);
      *this->json += text;
    }
    void operator=(const std::string &text) {
      *this->json += '"';
      for (const char c : text) {
        if (c == '"' || c == '\\')
          *this->json += '\\';
        *this->json += c;
      }
      *this->json += '"';
    }
    void operator=(const char *text) { *this = std::string(text); }
    // The templates of an action, which no test here builds
    template<typename T> T to() { return {}; }
  };
  std::string *json;
  Member operator[](const char *key) {
    *this->json += (this->json->size() > 1 ? ",\"" : "\"") + std::string(key) + "\":";
    return {this->json};
  }
};
struct JsonArray {
  template<typename T> T add() { return {}; }
};
inline const char *serialized(const char *json) { return json; }

namespace esphome::json {
inline std::string build_json(const std::function<void(JsonObject)> &fill) {
  std::string json = "{";
  fill(JsonObject{&json});
  return json + "}";
}
}  // namespace esphome::json
