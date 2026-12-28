#include "espnow2mqtt/description.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <set>
#include <string_view>
#include <tuple>

#include "espnow2mqtt/action.h"
#include "espnow2mqtt/alarm.h"
#include "espnow2mqtt/attributes.h"
#include "espnow2mqtt/date_time.h"
#include "espnow2mqtt/firmware.h"

namespace e2m {
namespace {

constexpr size_t kMaxKey = 32;
constexpr std::string_view kLibraryName = "espnow2mqtt ";
constexpr uint8_t kOptionsBit = 1 << 5;
constexpr uint8_t kRangeBit = 1 << 6;
constexpr uint8_t kAttributesBit = 1 << 7;
constexpr uint8_t kMaxDecimals = 9;
constexpr float kMaxRadioKhz = 4290000;  // so that it fits a uint32_t in Hz
// An id, a kind, the lengths of a key and a name, and the mask of its fields
constexpr size_t kMinEntitySize = 5;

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
    {EntityKind::Light, false, false},      {EntityKind::Cover, false, false},
    {EntityKind::Valve, false, false},      {EntityKind::Lock, false, false},
    {EntityKind::Fan, false, false},        {EntityKind::Climate, false, false},
    {EntityKind::Text, false, false},       {EntityKind::Tag, false, false},
    {EntityKind::Siren, false, false},      {EntityKind::Humidifier, false, false},
    {EntityKind::Date, false, false},       {EntityKind::Time, false, false},
    {EntityKind::DateTime, false, false},   {EntityKind::WaterHeater, false, false},
    {EntityKind::InfraredEmitter, false, false},
    {EntityKind::InfraredReceiver, false, false},
    {EntityKind::AlarmPanel, true, false},
    {EntityKind::Notify, false, false},
    {EntityKind::Presence, false, true},
    {EntityKind::Vacuum, false, false},     {EntityKind::LawnMower, false, false},
    {EntityKind::Picture, false, false},    {EntityKind::Action, false, false},
    {EntityKind::RadioTransmitter, false, false},
    {EntityKind::RadioReceiver, false, false},
};

const KindRule* find_kind(uint8_t kind) {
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
  if (description.area.size() > kMaxString) return Error::BadString;
  std::array<bool, 256> ids{};
  std::set<std::string_view> keys;
  for (const Entity& entity : description.entities) {
    const KindRule* rule = find_kind(static_cast<uint8_t>(entity.kind));
    if (!rule) return Error::UnknownKind;
    if (!valid_key(entity.key)) return Error::BadKey;
    if (ids[entity.id]) return Error::DuplicateId;
    ids[entity.id] = true;
    if (!keys.insert(entity.key).second) return Error::DuplicateKey;
    if (rule->needs_options && entity.options.empty()) return Error::MissingOptions;
    if (rule->needs_range && !entity.range) return Error::MissingRange;
    if (entity.options.size() > 255) return Error::TooLarge;
    if (entity.decimals && (entity.kind != EntityKind::Sensor || *entity.decimals > kMaxDecimals)) {
      return Error::BadValue;
    }
    if (entity.kind == EntityKind::Presence &&
        !(entity.range->max >= kMinAwayAfter && entity.range->max <= kMaxAwayAfter)) {
      return Error::MissingRange;
    }
    if (is_radio(entity.kind) && entity.range &&
        !(entity.range->min > 0 && entity.range->min <= entity.range->max &&
          entity.range->max <= kMaxRadioKhz)) {
      return Error::MissingRange;
    }
    if (entity.kind == EntityKind::AlarmPanel &&
        !std::all_of(entity.options.begin(), entity.options.end(), is_alarm_option)) {
      return Error::BadAttribute;
    }
    if (entity.kind == EntityKind::Action &&
        !std::all_of(entity.options.begin(), entity.options.end(), is_action_variable)) {
      return Error::BadAttribute;
    }
    if (Result<void> checked = check_attributes(entity); !checked) return checked;
  }
  return {};
}

void write_strings(Writer& w, const std::vector<std::string>& strings) {
  w.u8(static_cast<uint8_t>(strings.size()));
  for (const std::string& string : strings) w.str(string);
}

std::vector<std::string> read_strings(Reader& r) {
  std::vector<std::string> strings;
  const uint8_t count = r.u8();
  for (uint8_t i = 0; i < count && !r.failed(); ++i) strings.push_back(r.str());
  return strings;
}

// The decimals of a sensor travel as its only option, because the mask has no bit
// left, and a bridge from before 0.5.0 ignores the options of a sensor.
std::vector<std::string> wire_options(const Entity& entity) {
  if (entity.decimals) return {std::string(1, static_cast<char>('0' + *entity.decimals))};
  return entity.options;
}

void take_decimals(Entity& entity) {
  if (entity.kind != EntityKind::Sensor || entity.options.size() != 1) return;
  const std::string& text = entity.options.front();
  if (text.size() != 1 || text[0] < '0' || text[0] > '9') return;
  entity.decimals = static_cast<uint8_t>(text[0] - '0');
  entity.options.clear();
}

void write_entity(Writer& w, const Entity& entity) {
  const std::vector<std::string> options = wire_options(entity);
  w.u8(entity.id);
  w.u8(static_cast<uint8_t>(entity.kind));
  w.str(entity.key);
  w.str(entity.name);

  uint8_t fields = 0;
  for (size_t bit = 0; bit < std::size(kOptionalStrings); ++bit) {
    if (entity.*kOptionalStrings[bit]) fields |= 1 << bit;
  }
  if (!options.empty()) fields |= kOptionsBit;
  if (entity.range) fields |= kRangeBit;
  if (!entity.attributes.empty()) fields |= kAttributesBit;
  w.u8(fields);

  for (OptionalString field : kOptionalStrings) {
    if (entity.*field) w.str(*(entity.*field));
  }
  if (!options.empty()) write_strings(w, options);
  if (entity.range) {
    w.f32(entity.range->min);
    w.f32(entity.range->max);
    w.f32(entity.range->step);
  }
  if (!entity.attributes.empty()) {
    w.u8(static_cast<uint8_t>(entity.attributes.size()));
    for (const AttrSpec& spec : entity.attributes) {
      w.u8(static_cast<uint8_t>(spec.attr));
      write_strings(w, spec.options);
    }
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

  const KindRule* rule = find_kind(kind);
  if (!rule) return Error::UnknownKind;
  entity.kind = rule->kind;

  for (size_t bit = 0; bit < std::size(kOptionalStrings); ++bit) {
    if (fields & (1 << bit)) entity.*kOptionalStrings[bit] = r.str();
  }
  if (fields & kOptionsBit) entity.options = read_strings(r);
  take_decimals(entity);
  if (fields & kRangeBit) entity.range = Range{r.f32(), r.f32(), r.f32()};
  if (fields & kAttributesBit) {
    const uint8_t count = r.u8();
    for (uint8_t i = 0; i < count && !r.failed(); ++i) {
      const Attr attr = static_cast<Attr>(r.u8());
      entity.attributes.push_back(AttrSpec{attr, read_strings(r)});
    }
  }
  return entity;
}

Bytes hints_of(const std::vector<Entity>& entities) {
  Bytes hints;
  for (const Entity& entity : entities) {
    if (entity.hints != 0) hints.insert(hints.end(), {entity.id, entity.hints});
  }
  return hints;
}

void take_hints(std::vector<Entity>& entities, ByteView hints) {
  Reader r(hints);
  while (r.left() >= 2) {
    const uint8_t id = r.u8();
    const uint8_t of_entity = r.u8();
    for (Entity& entity : entities) {
      if (entity.id == id) entity.hints = of_entity;
    }
  }
}

}  // namespace

bool operator==(const Range& a, const Range& b) {
  return a.min == b.min && a.max == b.max && a.step == b.step;
}

bool operator==(const AttrSpec& a, const AttrSpec& b) {
  return a.attr == b.attr && a.options == b.options;
}

bool operator==(const Entity& a, const Entity& b) {
  return std::tie(a.id, a.kind, a.key, a.name, a.unit, a.device_class, a.state_class,
                  a.entity_category, a.icon, a.decimals, a.options, a.range, a.attributes,
                  a.hints) ==
         std::tie(b.id, b.kind, b.key, b.name, b.unit, b.device_class, b.state_class,
                  b.entity_category, b.icon, b.decimals, b.options, b.range,
                  b.attributes, b.hints);
}

bool operator==(const Description& a, const Description& b) {
  return std::tie(a.name, a.model, a.sw_version, a.expire_after_s, a.entities, a.product, a.build,
                  a.area) == std::tie(b.name, b.model, b.sw_version, b.expire_after_s, b.entities,
                                      b.product, b.build, b.area);
}

std::string with_library_version(std::string sw_version) {
  const std::string library = std::string(kLibraryName) + kLibraryVersion;
  if (sw_version.empty()) return library;
  const std::string both = sw_version + " (" + library + ")";
  return both.size() > kMaxString ? sw_version : both;
}

std::string without_library_version(std::string sw_version) {
  if (sw_version.compare(0, kLibraryName.size(), kLibraryName) == 0) return "";
  const size_t at = sw_version.rfind(" (" + std::string(kLibraryName));
  if (at != std::string::npos) sw_version.resize(at);
  return sw_version;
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
  const Bytes hints = hints_of(description.entities);
  const std::string& area = description.area;
  if (!description.product.empty() || !hints.empty() || !area.empty()) {
    w.str(description.product);
    w.u32(description.product.empty() ? 0 : description.build);
  }
  if (!hints.empty()) {
    w.u8(kHintsExtra);
    w.u16(static_cast<uint16_t>(hints.size()));
    w.bytes(hints);
  }
  if (!area.empty()) {
    w.u8(kAreaExtra);
    w.u16(static_cast<uint16_t>(area.size()));
    w.bytes(ByteView(reinterpret_cast<const uint8_t*>(area.data()), area.size()));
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
  // All at once: a list that grows by itself needs up to three times the memory for a moment.
  // No more than the bytes can hold, whatever the count says.
  description.entities.reserve(std::min<size_t>(count, r.left() / kMinEntitySize));
  for (uint8_t i = 0; i < count && !r.failed(); ++i) {
    Result<Entity> entity = read_entity(r);
    if (!entity) return entity.error();
    description.entities.push_back(std::move(*entity));
  }
  if (!r.failed() && !r.at_end()) {
    description.product = r.str();
    description.build = r.u32();
    // Without a product, the two only hold the place in front of extras
    const bool is_empty = description.product.empty();
    if (!r.failed() && is_empty && (description.build != 0 || r.at_end())) {
      return Error::TrailingBytes;
    }
  }
  while (!r.failed() && !r.at_end()) {
    const uint8_t type = r.u8();
    const ByteView extra = r.bytes(r.u16());
    if (r.failed()) break;
    if (type == kHintsExtra) take_hints(description.entities, extra);
    // The device works without its area, so one that is too long only goes away
    if (type == kAreaExtra && extra.size() <= kMaxString) {
      description.area.assign(reinterpret_cast<const char*>(extra.data()), extra.size());
    }
    // The others are from a newer device
    if (type >= kFirstNeededExtra) return Error::Unsupported;
  }
  if (Result<void> status = r.finish(); !status) return status.error();
  if (Result<void> rules = check_rules(description); !rules) return rules.error();
  return description;
}

Result<void> check_storable(ByteView encoded, const Description& description) {
  if (encoded.size() > kMaxStoredDescription) return Error::TooLarge;
  size_t count = description.entities.size();
  for (const Entity& entity : description.entities) count += entity.attributes.size();
  if (count > kMaxStoredEntities) return Error::TooLarge;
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

const Entity* find_entity(const Description& description, std::string_view key) {
  for (const Entity& entity : description.entities) {
    if (entity.key == key) return &entity;
  }
  return nullptr;
}

const Entity* find_presence(const Description& description) {
  for (const Entity& entity : description.entities) {
    if (entity.kind == EntityKind::Presence) return &entity;
  }
  return nullptr;
}

Result<void> check_alarm_command(const Entity& entity, std::string_view text) {
  if (text.size() > kMaxString) return Error::BadString;
  const std::optional<AlarmCommand> command = parse_alarm_command(text);
  if (!command) return Error::BadValue;
  if (command->action == AlarmAction::Disarm) return {};
  std::string feature(text.substr(0, text.find(' ')));
  for (char& c : feature) c = c == '_' ? c : static_cast<char>(c - 'A' + 'a');
  return entity.has_option(feature) ? Result<void>() : Error::BadValue;
}

Result<void> check_item(const Description& description, const ReportItem& item) {
  const Entity* entity = find_entity(description, item.entity_id);
  if (!entity) return Error::UnknownEntity;
  const Attributes* attributes = std::get_if<Attributes>(&item.value);
  if (has_attributes(entity->kind)) {
    if (attributes) return check_attributes(*entity, *attributes);
    return std::holds_alternative<Unknown>(item.value) ? Result<void>() : Error::BadValue;
  }
  if (attributes) return Error::BadValue;
  const Part* part = std::get_if<Part>(&item.value);
  if (comes_in_parts(entity->kind)) {
    if (!part) return Error::BadValue;
    const bool fits = part->index < part->count && part->count <= kMaxParts;
    return fits && !part->data.empty() ? Result<void>() : Error::BadPart;
  }
  if (part || entity->kind == EntityKind::Presence || entity->kind == EntityKind::Picture) {
    return Error::BadValue;
  }
  const EnumIndex* choice = std::get_if<EnumIndex>(&item.value);
  if (entity->kind == EntityKind::AlarmPanel) {
    if (const std::string* command = std::get_if<std::string>(&item.value)) {
      return check_alarm_command(*entity, *command);
    }
    const bool is_state = choice && choice->index < kAlarmStates;
    return is_state || std::holds_alternative<Unknown>(item.value) ? Result<void>()
                                                                   : Error::BadValue;
  }
  if (choice && choice->index >= entity->options.size()) return Error::BadValue;
  const bool can_be_event = choice || std::holds_alternative<Unknown>(item.value);
  if (entity->kind == EntityKind::Event && !can_be_event) return Error::BadValue;
  const std::string* text = std::get_if<std::string>(&item.value);
  if (text && text->size() > kMaxString) return Error::BadString;
  const bool can_be_tag = text ? !text->empty() : std::holds_alternative<Unknown>(item.value);
  if (entity->kind == EntityKind::Tag && !can_be_tag) return Error::BadValue;
  if (is_date_or_time(entity->kind)) {
    if (std::holds_alternative<Unknown>(item.value)) return {};
    if (!text || date_time_text(entity->kind, *text) != *text) return Error::BadValue;
  }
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
