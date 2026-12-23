#include "espnow2mqtt/description.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <set>
#include <string_view>
#include <tuple>

#include "espnow2mqtt/firmware.h"

namespace e2m {
namespace {

constexpr size_t kMaxKey = 32;
constexpr uint8_t kOptionsBit = 1 << 5;
constexpr uint8_t kRangeBit = 1 << 6;
constexpr uint8_t kKnownFieldBits = 0x7F;

// Bits 0 to 4 of the field-present mask, in wire order.
using OptionalString = std::optional<std::string> Entity::*;
constexpr OptionalString kOptionalStrings[] = {
    &Entity::unit, &Entity::device_class, &Entity::state_class, &Entity::entity_category,
    &Entity::icon,
};

struct KindRule {
  EntityKind kind;
  bool needs_options;
  bool needs_range;
};

constexpr KindRule kKindRules[] = {
    {EntityKind::Sensor, false, false},     {EntityKind::BinarySensor, false, false},
    {EntityKind::Event, true, false},       {EntityKind::TextSensor, false, false},
    {EntityKind::Number, false, true},      {EntityKind::Switch, false, false},
    {EntityKind::Select, true, false},      {EntityKind::Button, false, false},
};

const KindRule* find_rule(uint8_t kind) {
  for (const KindRule& rule : kKindRules) {
    if (static_cast<uint8_t>(rule.kind) == kind) return &rule;
  }
  return nullptr;
}

bool valid_key(const std::string& key) {
  if (key.empty() || key.size() > kMaxKey) return false;
  return std::all_of(key.begin(), key.end(), [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
  });
}

Result<void> check_rules(const Description& description) {
  if (description.entities.size() > 255) return Error::TooLarge;
  if (!description.product.empty() && !valid_product(description.product)) return Error::BadKey;
  std::array<bool, 256> ids{};
  std::set<std::string_view> keys;
  for (const Entity& entity : description.entities) {
    const KindRule* rule = find_rule(static_cast<uint8_t>(entity.kind));
    if (!rule) return Error::UnknownKind;
    if (!valid_key(entity.key)) return Error::BadKey;
    if (ids[entity.id]) return Error::DuplicateId;
    ids[entity.id] = true;
    if (!keys.insert(entity.key).second) return Error::DuplicateKey;
    if (rule->needs_options && entity.options.empty()) return Error::MissingOptions;
    if (rule->needs_range && !entity.range) return Error::MissingRange;
    if (entity.options.size() > 255) return Error::TooLarge;
  }
  return {};
}

void write_entity(Writer& w, const Entity& entity) {
  w.u8(entity.id);
  w.u8(static_cast<uint8_t>(entity.kind));
  w.str(entity.key);
  w.str(entity.name);

  uint8_t fields = 0;
  for (size_t bit = 0; bit < std::size(kOptionalStrings); ++bit) {
    if (entity.*kOptionalStrings[bit]) fields |= 1 << bit;
  }
  if (!entity.options.empty()) fields |= kOptionsBit;
  if (entity.range) fields |= kRangeBit;
  w.u8(fields);

  for (OptionalString field : kOptionalStrings) {
    if (entity.*field) w.str(*(entity.*field));
  }
  if (!entity.options.empty()) {
    w.u8(static_cast<uint8_t>(entity.options.size()));
    for (const std::string& option : entity.options) w.str(option);
  }
  if (entity.range) {
    w.f32(entity.range->min);
    w.f32(entity.range->max);
    w.f32(entity.range->step);
  }
}

Result<Entity> read_entity(Reader& r) {
  Entity entity;
  entity.id = r.u8();
  uint8_t kind = r.u8();
  entity.key = r.str();
  entity.name = r.str();
  uint8_t fields = r.u8();
  if (Result<void> status = r.status(); !status) return status.error();

  const KindRule* rule = find_rule(kind);
  if (!rule) return Error::UnknownKind;
  entity.kind = rule->kind;
  if (fields & ~kKnownFieldBits) return Error::UnknownField;

  for (size_t bit = 0; bit < std::size(kOptionalStrings); ++bit) {
    if (fields & (1 << bit)) entity.*kOptionalStrings[bit] = r.str();
  }
  if (fields & kOptionsBit) {
    uint8_t count = r.u8();
    for (uint8_t i = 0; i < count && !r.failed(); ++i) entity.options.push_back(r.str());
  }
  if (fields & kRangeBit) entity.range = Range{r.f32(), r.f32(), r.f32()};
  return entity;
}

}  // namespace

bool operator==(const Range& a, const Range& b) {
  return a.min == b.min && a.max == b.max && a.step == b.step;
}

bool operator==(const Entity& a, const Entity& b) {
  return std::tie(a.id, a.kind, a.key, a.name, a.unit, a.device_class, a.state_class,
                  a.entity_category, a.icon, a.options, a.range) ==
         std::tie(b.id, b.kind, b.key, b.name, b.unit, b.device_class, b.state_class,
                  b.entity_category, b.icon, b.options, b.range);
}

bool operator==(const Description& a, const Description& b) {
  return std::tie(a.name, a.model, a.sw_version, a.expire_after_s, a.entities, a.product,
                  a.build) == std::tie(b.name, b.model, b.sw_version, b.expire_after_s, b.entities,
                                       b.product, b.build);
}

Result<Bytes> encode(const Description& description) {
  if (Result<void> rules = check_rules(description); !rules) return rules.error();
  Writer w(kMaxDescription);
  w.str(description.name);
  w.str(description.model);
  w.str(description.sw_version);
  w.u16(description.expire_after_s);
  w.u8(static_cast<uint8_t>(description.entities.size()));
  for (const Entity& entity : description.entities) write_entity(w, entity);
  if (!description.product.empty()) {
    w.str(description.product);
    w.u32(description.build);
  }
  return std::move(w).finish();
}

Result<Description> decode_description(ByteView encoded) {
  Reader r(encoded);
  Description description;
  description.name = r.str();
  description.model = r.str();
  description.sw_version = r.str();
  description.expire_after_s = r.u16();
  uint8_t count = r.u8();
  for (uint8_t i = 0; i < count && !r.failed(); ++i) {
    Result<Entity> entity = read_entity(r);
    if (!entity) return entity.error();
    description.entities.push_back(std::move(*entity));
  }
  if (!r.failed() && !r.at_end()) {
    description.product = r.str();
    description.build = r.u32();
    if (!r.failed() && description.product.empty()) return Error::TrailingBytes;
  }
  if (Result<void> status = r.finish(); !status) return status.error();
  if (Result<void> rules = check_rules(description); !rules) return rules.error();
  return description;
}

Result<void> check_storable(ByteView encoded, const Description& description) {
  if (encoded.size() > kMaxStoredDescription) return Error::TooLarge;
  if (description.entities.size() > kMaxStoredEntities) return Error::TooLarge;
  for (const Entity& entity : description.entities) {
    if (std::string_view(entity.key).substr(0, kReservedPrefix.size()) == kReservedPrefix) {
      return Error::ReservedKey;
    }
  }
  return {};
}

const Entity* find_entity(const Description& description, uint8_t id) {
  for (const Entity& entity : description.entities) {
    if (entity.id == id) return &entity;
  }
  return nullptr;
}

Result<void> check_item(const Description& description, const ReportItem& item) {
  const Entity* entity = find_entity(description, item.entity_id);
  if (!entity) return Error::UnknownEntity;
  const EnumIndex* choice = std::get_if<EnumIndex>(&item.value);
  if (choice && choice->index >= entity->options.size()) return Error::BadValue;
  const bool can_be_event = choice || std::holds_alternative<Unknown>(item.value);
  if (entity->kind == EntityKind::Event && !can_be_event) return Error::BadValue;
  const std::string* text = std::get_if<std::string>(&item.value);
  if (text && text->size() > kMaxString) return Error::BadString;
  return {};
}

uint16_t description_hash(ByteView encoded) {
  uint16_t crc = 0xFFFF;
  for (uint8_t byte : encoded) {
    crc ^= static_cast<uint16_t>(byte << 8);
    for (int bit = 0; bit < 8; ++bit) {
      crc = (crc & 0x8000) ? static_cast<uint16_t>((crc << 1) ^ 0x1021)
                           : static_cast<uint16_t>(crc << 1);
    }
  }
  return crc;
}

Result<std::vector<Bytes>> split_description(ByteView encoded) {
  size_t count = std::max<size_t>(1, (encoded.size() + kDescribeChunk - 1) / kDescribeChunk);
  if (count > 255) return Error::TooLarge;
  std::vector<Bytes> parts;
  for (size_t i = 0; i < count; ++i) {
    ByteView chunk = encoded.skip(i * kDescribeChunk).first(kDescribeChunk);
    Bytes part = {static_cast<uint8_t>(i), static_cast<uint8_t>(count)};
    part.insert(part.end(), chunk.begin(), chunk.end());
    parts.push_back(std::move(part));
  }
  return parts;
}

Result<std::optional<Bytes>> DescribeAssembler::add(uint16_t desc_hash, ByteView payload) {
  Reader r(payload);
  uint8_t part = r.u8();
  uint8_t count = r.u8();
  if (r.failed()) return Error::Truncated;
  if (count == 0 || part >= count) return Error::BadPart;
  // Every chunk before the last one is full.
  if ((count - 1) * kDescribeChunk > max_size_) return Error::TooLarge;

  if (desc_hash != desc_hash_ || count != parts_.size()) {
    desc_hash_ = desc_hash;
    parts_.assign(count, std::nullopt);
  }
  if (!parts_[part]) {
    ByteView chunk = r.rest();
    parts_[part] = Bytes(chunk.begin(), chunk.end());
  }
  size_t size = 0;
  bool complete = true;
  for (const std::optional<Bytes>& p : parts_) {
    if (p) size += p->size();
    else complete = false;
  }
  if (size > max_size_) {
    parts_.clear();
    return Error::TooLarge;
  }
  if (!complete) return std::optional<Bytes>();

  Bytes encoded;
  for (const std::optional<Bytes>& p : parts_) encoded.insert(encoded.end(), p->begin(), p->end());
  parts_.clear();
  if (description_hash(encoded) != desc_hash) return Error::HashMismatch;
  return std::optional<Bytes>(std::move(encoded));
}

}  // namespace e2m
