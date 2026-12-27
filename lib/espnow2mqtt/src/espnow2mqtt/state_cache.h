#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "espnow2mqtt/toolchain.h"

namespace e2m {

// A device that asks for this gets the time, in seconds since 1970. The bridge answers it
// by itself, so the time isn't as old as the last message of Home Assistant.
inline constexpr char kTimePath[] = "bridge.time";

// As many whole characters from the start of a UTF-8 text as have room in size bytes.
std::string_view cut(std::string_view text, size_t size);

// The latest Home Assistant states that devices asked for. mqtt_statestream
// publishes them, retained, under the base topic "statestream".
class StateCache {
 public:
  static constexpr size_t kMaxPaths = 64;

  struct Answer {
    std::vector<std::optional<std::string>> values;  // nullopt until the topic has a message
    std::vector<std::string> subscribe;
    std::vector<std::string> unsubscribe;
  };

  // Starts to cache every new path. The path that was asked for the longest
  // time ago makes room.
  Answer ask(const std::vector<std::string>& paths);

  // Returns the path whose value changed, if any.
  std::optional<std::string> update(std::string_view topic, std::string_view payload);

  std::vector<std::string> topics() const;

 private:
  struct Entry {
    std::string path;
    std::string topic;
    std::optional<std::string> value;
    uint32_t asked;
  };

  std::vector<Entry> entries_;
  uint32_t asks_ = 0;
};

}  // namespace e2m
