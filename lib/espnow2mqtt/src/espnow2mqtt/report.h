#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "espnow2mqtt/bytes.h"

namespace e2m {

using Unknown = std::monostate;

// An index into the entity's options.
struct EnumIndex {
  uint8_t index = 0;
};

inline bool operator==(EnumIndex a, EnumIndex b) { return a.index == b.index; }

// What an entity with several values has, such as a light. docs/protocol.md says which
// entity has which.
enum class Attr : uint8_t {
  On = 1,
  Brightness = 2,   // 0 to 255
  ColorTemp = 3,    // in mireds, which is 1000000 / kelvin
  Color = 4,        // 0xRRGGBB
  Effect = 5,       // an index into its options
  Transition = 6,   // in seconds. Only in commands
  Position = 7,     // in percent. 0 is closed
  Tilt = 8,         // in percent. 0 is closed
  Motion = 9,       // a Motion. In a command, it only stops
  Lock = 10,        // a LockState
  Latch = 11,       // 1 opens the door. Only in commands
  Speed = 12,       // 0 to the maximum of the entity's range
  Oscillating = 13,
  Direction = 14,   // 0 forward, 1 reverse
  Preset = 15,      // an index into its options, or kNoOption
  Mode = 16,        // an index into its options
  Action = 17,      // a ClimateAction, a HumidifierAction or a RobotState
  CurrentTemperature = 18,
  TargetTemperature = 19,
  TargetLow = 20,
  TargetHigh = 21,
  FanMode = 22,     // an index into its options
  SwingMode = 23,   // an index into its options
  CurrentHumidity = 24,
  Tone = 25,        // an index into its options
  Volume = 26,      // in percent
  Duration = 27,    // in seconds, after which it is off again. Only in commands
  TargetHumidity = 28,  // in percent
  Task = 29,        // an index into its options, which are what a robot can do. Only in commands
  Flash = 30,       // for how many seconds, and then as before. Only in commands
};

constexpr float kNoOption = -1;

enum class Motion : uint8_t { Stopped, Opening, Closing };
enum class LockState : uint8_t { Locked, Unlocked, Locking, Unlocking, Jammed, Opening, Open };
enum class ClimateAction : uint8_t {
  Off, Idle, Heating, Cooling, Drying, Fan, Preheating, Defrosting
};
enum class HumidifierAction : uint8_t { Off, Idle, Humidifying, Drying };
// Of a Vacuum or a LawnMower. Working is cleaning or mowing.
enum class RobotState : uint8_t { Working, Docked, Paused, Idle, Returning, Error };

// The values of such an entity, each at most once. Every one of them is a number.
class Attributes {
 public:
  struct Item {
    // Also takes a bool, a whole number or one of the enums above.
    template <class T>
    Item(Attr which, T number) : attr(which), value(static_cast<float>(number)) {}

    Attr attr;
    float value;
  };

  Attributes() = default;
  Attributes(std::initializer_list<Item> items) {
    for (const Item& item : items) set(item.attr, item.value);
  }

  template <class T>
  Attributes& set(Attr attr, T value) {
    const Item newest(attr, value);
    for (Item& item : items_) {
      if (item.attr != attr) continue;
      item = newest;
      return *this;
    }
    items_.push_back(newest);
    return *this;
  }

  std::optional<float> get(Attr attr) const {
    for (const Item& item : items_) {
      if (item.attr == attr) return item.value;
    }
    return std::nullopt;
  }

  void remove(Attr attr) {
    for (size_t i = 0; i < items_.size(); ++i) {
      if (items_[i].attr == attr) {
        items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(i));
        return;
      }
    }
  }

  bool has(Attr attr) const { return get(attr).has_value(); }
  const std::vector<Item>& items() const { return items_; }

 private:
  std::vector<Item> items_;
};

inline bool operator==(const Attributes& a, const Attributes& b) {
  if (a.items().size() != b.items().size()) return false;
  for (const Attributes::Item& item : a.items()) {
    if (b.get(item.attr) != item.value) return false;
  }
  return true;
}

// A piece of what is too long for one packet. All pieces of it travel in their order, and
// a value with a count of 1 is the whole of it, however long that is.
struct Part {
  uint8_t index = 0;
  uint8_t count = 1;
  Bytes data;
};

inline bool operator==(const Part& a, const Part& b) {
  return a.index == b.index && a.count == b.count && a.data == b.data;
}

constexpr size_t kPartSize = 198;  // so that each one fits a Report and a Set
constexpr size_t kMaxParts = 10;
constexpr size_t kMaxContent = kMaxParts * kPartSize;

// The content must have 1 to kMaxContent bytes.
Result<std::vector<Part>> split(ByteView content);

// Puts the content back together. A part that is missing makes the rest useless.
class PartAssembler {
 public:
  // The whole, once its last part is there.
  std::optional<Part> add(uint8_t entity_id, const Part& part);

 private:
  Bytes content_;
  uint8_t entity_id_ = 0;
  uint8_t count_ = 0;
  uint8_t next_ = 0;
};

// The alternative's index is its wire tag: Unknown 0, Bool 1, I32 2, F32 3,
// Str 4, Enum 5, Attributes 6, Part 7.
using Value =
    std::variant<Unknown, bool, int32_t, float, std::string, EnumIndex, Attributes, Part>;

struct ReportItem {
  uint8_t entity_id = 0;
  Value value;
};

inline bool operator==(const ReportItem& a, const ReportItem& b) {
  return a.entity_id == b.entity_id && a.value == b.value;
}

struct Report {
  std::vector<ReportItem> items;
};

inline bool operator==(const Report& a, const Report& b) { return a.items == b.items; }

Result<Bytes> encode(const Report& report);
Result<Report> decode_report(ByteView payload);

// The item list of a Report and of a Set: count u8, then the items.
void write_items(Writer& w, const std::vector<ReportItem>& items);
Result<std::vector<ReportItem>> read_items(Reader& r);
size_t encoded_size(const ReportItem& item);

}  // namespace e2m
