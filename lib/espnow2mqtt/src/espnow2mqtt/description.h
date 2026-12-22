#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "espnow2mqtt/bytes.h"
#include "espnow2mqtt/protocol.h"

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
};

struct Range {
  float min = 0;
  float max = 0;
  float step = 0;
};

struct Entity {
  uint8_t id = 0;
  EntityKind kind = EntityKind::Sensor;
  std::string key;
  std::string name;
  std::optional<std::string> unit;
  std::optional<std::string> device_class;
  std::optional<std::string> state_class;
  std::optional<std::string> entity_category;
  std::optional<std::string> icon;
  std::vector<std::string> options;
  std::optional<Range> range;
};

struct Description {
  std::string name;
  std::string model;
  std::string sw_version;
  uint16_t expire_after_s = 0;
  std::vector<Entity> entities;
};

bool operator==(const Range& a, const Range& b);
bool operator==(const Entity& a, const Entity& b);
bool operator==(const Description& a, const Description& b);

// Both directions apply the same rules, so a description that encodes also
// decodes. decode_description is the trust boundary for device data.
Result<Bytes> encode(const Description& description);
Result<Description> decode_description(ByteView encoded);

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
