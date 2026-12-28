#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "espnow2mqtt/bytes.h"
#include "espnow2mqtt/protocol.h"
#include "espnow2mqtt/report.h"

namespace e2m {

enum class EntityKind : uint8_t {
  Sensor = 1,
  BinarySensor = 2,
  Event = 3,
  TextSensor = 4,
  Number = 5,
  Switch = 6,
  Select = 7,
  Button = 8,
  // These have several values at once: Entity::attributes says which.
  Light = 9,
  Cover = 10,
  Valve = 11,
  Lock = 12,
  Fan = 13,
  Climate = 14,
  Text = 15,
  Tag = 16,  // a scanner of tags. It has no state
  Siren = 17,       // has several values, too
  Humidifier = 18,  // so does this. Also a dehumidifier
  Date = 19,
  Time = 20,
  DateTime = 21,
  WaterHeater = 22,  // has several values, too
  // They have no state. A signal is a Part or several, and so is a message.
  InfraredEmitter = 23,
  InfraredReceiver = 24,
  AlarmPanel = 25,  // its options are in alarm.h
  Notify = 26,      // gets messages for people
  Presence = 27,    // the bridge says if the device is home
  // They have several values, too.
  Vacuum = 28,
  LawnMower = 29,
  Picture = 30,  // from a camera. It has no state, and its pictures have a packet of their own
  // Runs something on the device with the values that Home Assistant gives it. It has no state
  // and no entity in Home Assistant. Its values are in action.h
  Action = 31,
  // They have no state. A signal is a Part or several, see radio.h
  RadioTransmitter = 32,
  RadioReceiver = 33,
};

// What happens on such an entity is reported once and never again.
inline bool happens_once(EntityKind kind) {
  return kind == EntityKind::Event || kind == EntityKind::Tag ||
         kind == EntityKind::InfraredReceiver || kind == EntityKind::Picture ||
         kind == EntityKind::RadioReceiver;
}

// What goes to it or comes from it can be too long for one packet. No later one replaces it.
inline bool comes_in_parts(EntityKind kind) {
  return kind == EntityKind::InfraredEmitter || kind == EntityKind::InfraredReceiver ||
         kind == EntityKind::Notify || kind == EntityKind::Action ||
         kind == EntityKind::RadioTransmitter || kind == EntityKind::RadioReceiver;
}

inline bool is_radio(EntityKind kind) {
  return kind == EntityKind::RadioTransmitter || kind == EntityKind::RadioReceiver;
}

struct Range {
  float min = 0;
  float max = 0;
  float step = 0;
};

// Something that a light or another entity with several values can do.
struct AttrSpec {
  Attr attr = Attr::On;
  std::vector<std::string> options{};  // of an effect, a mode, a preset or a tone
};

// How Home Assistant shows an entity, for Entity::hints. The bridge ignores a hint that doesn't
// fit the kind of the entity, or that it doesn't know.
inline constexpr uint8_t kHintPassword = 1 << 0;  // of a Text: dots instead of what it is
inline constexpr uint8_t kHintDisabled = 1 << 1;  // the user has to enable the entity first
inline constexpr uint8_t kHintBox = 1 << 2;       // of a Number: a field to type in
inline constexpr uint8_t kHintSlider = 1 << 3;    // of a Number
inline constexpr uint8_t kHintAssumed = 1 << 4;   // of a Switch: it can't know its state for sure
inline constexpr uint8_t kHintFlash = 1 << 5;     // of a Light: it obeys Attr::Flash

struct Entity {
  uint8_t id = 0;
  EntityKind kind = EntityKind::Sensor;
  // With the {}, a device can name only the fields it needs without a warning.
  std::string key{};
  std::string name{};
  std::optional<std::string> unit{};
  std::optional<std::string> device_class{};
  std::optional<std::string> state_class{};
  std::optional<std::string> entity_category{};
  std::optional<std::string> icon{};
  // How many Home Assistant shows of a Sensor, 0 to 9. Without it, that depends on the unit.
  std::optional<uint8_t> decimals{};
  std::vector<std::string> options{};
  // Of a Number, a color temperature in mireds, a fan's speeds (only max counts), the
  // target temperatures of a thermostat or a water heater, or the length of a Text. The max
  // of a Presence is for how many seconds the device can be silent and still be home. Of a
  // radio, the frequencies that it can use, in kHz. Without it, that is any.
  std::optional<Range> range{};
  std::vector<AttrSpec> attributes{};
  uint8_t hints{};  // such as kHintPassword. They need a bridge from 0.34.0 on

  bool has_option(std::string_view option) const {
    return std::find(options.begin(), options.end(), option) != options.end();
  }
};

struct Description {
  std::string name;
  std::string model;
  std::string sw_version;
  uint16_t expire_after_s = 0;
  std::vector<Entity> entities;
  // The firmware, if the device can get updates through the bridge.
  std::string product{};  // empty if it can't
  uint32_t build = 0;
  // Where the device is, such as "Kitchen", with up to kMaxString bytes. Home Assistant puts a
  // device there that it sees for the first time. A bridge before 0.37.0 leaves it out
  std::string area{};
};

bool operator==(const Range& a, const Range& b);
bool operator==(const AttrSpec& a, const AttrSpec& b);
bool operator==(const Entity& a, const Entity& b);
bool operator==(const Description& a, const Description& b);

// Both directions apply the same rules, so a description that encodes also
// decodes. decode_description is the trust boundary for device data.
Result<Bytes> encode(const Description& description);
Result<Description> decode_description(ByteView encoded);

// A description can end with extras: for each, its type, the number of its bytes as a u16, and
// these bytes. That is the room for the fields of later versions. A bridge skips a type that it
// doesn't know, so the device still works without what the field is for. From this type on it
// refuses the description instead, for a field that a device can't do without.
// A bridge before 0.32.0 refuses every extra, so a device sends one only for what its user has
// set, and never one for all devices.
constexpr uint8_t kFirstNeededExtra = 128;
constexpr uint8_t kHintsExtra = 1;  // for each entity with hints, its id and Entity::hints
constexpr uint8_t kAreaExtra = 2;   // the bytes of Description::area

// The version of a device's firmware with that of this library behind it, such as
// "1.2.0 (espnow2mqtt 0.8.1)". It has no field of its own, because an older bridge
// refuses a description with one that it doesn't know.
std::string with_library_version(std::string sw_version);
std::string without_library_version(std::string sw_version);

// What the bridge stores at most for one device, so that a device can't fill
// its memory. A device checks the same limits before it sends anything.
constexpr size_t kMaxStoredDescription = 4096;  // 64 usual sensors. It was 2048 before 0.33.0
constexpr size_t kMaxStoredEntities = 64;  // where each attribute counts as one more

// Keys that start with this belong to the entities that the library adds.
inline constexpr std::string_view kReservedPrefix = "e2m_";

Result<void> check_storable(ByteView encoded, const Description& description);

constexpr float kMinAwayAfter = 10;                // seconds
constexpr float kMaxAwayAfter = 7 * 24 * 60 * 60;

const Entity* find_presence(const Description& description);
const Entity* find_entity(const Description& description, uint8_t id);
const Entity* find_entity(const Description& description, std::string_view key);

// Whether the alarm can do that. It says nothing about the code.
Result<void> check_alarm_command(const Entity& entity, std::string_view text);

// Whether this item of a Report or a Set fits the entity.
Result<void> check_item(const Description& description, const ReportItem& item);

// CRC-16/CCITT-FALSE of the encoded description. Goes in every header.
uint16_t description_hash(ByteView encoded);

constexpr size_t kDescribeChunk = kMaxSealedPayload - 2;
constexpr size_t kMaxDescription = 255 * kDescribeChunk;

// Each payload is part u8 | part_count u8 | chunk, and fits one sealed frame.
Result<std::vector<Bytes>> split_description(ByteView encoded);

// Collects Describe payloads of one device in any order. Returns the encoded
// description once every part has arrived and its hash matches desc_hash.
// Refuses a description larger than max_size, from part_count alone if it can.
class DescribeAssembler {
 public:
  explicit DescribeAssembler(size_t max_size = kMaxDescription) : max_size_(max_size) {}

  Result<std::optional<Bytes>> add(uint16_t desc_hash, ByteView payload);

 private:
  size_t max_size_;
  uint16_t desc_hash_ = 0;
  std::vector<std::optional<Bytes>> parts_;
};

}  // namespace e2m
