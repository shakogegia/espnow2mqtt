#include "check.h"
#include "espnow2mqtt/description.h"

using namespace e2m;

namespace {

Bytes cat(std::initializer_list<Bytes> parts) {
  Bytes out;
  for (const Bytes& p : parts) out.insert(out.end(), p.begin(), p.end());
  return out;
}

Bytes str(std::string_view s) {
  Bytes out = {static_cast<uint8_t>(s.size())};
  out.insert(out.end(), s.begin(), s.end());
  return out;
}

// Wire bytes of an entity named "Name": id, kind, key, name, then `fields`
// (the field-present mask and the fields it announces).
Bytes entity(uint8_t id, uint8_t kind, std::string_view key, Bytes fields = {0x00}) {
  return cat({{id, kind}, str(key), str("Name"), fields});
}

Bytes description_with(std::initializer_list<Bytes> entities) {
  Bytes out = cat({str("Dev"), str("M1"), str("1.0"), check::hex("0000")});
  out.push_back(static_cast<uint8_t>(entities.size()));
  for (const Bytes& e : entities) out.insert(out.end(), e.begin(), e.end());
  return out;
}

Entity make_entity(uint8_t id, EntityKind kind, std::string key, std::string name) {
  Entity e;
  e.id = id;
  e.kind = kind;
  e.key = std::move(key);
  e.name = std::move(name);
  return e;
}

Description every_field() {
  Description d;
  d.name = "Hallway";
  d.model = "HW-2";
  d.sw_version = "2.3.1";
  d.expire_after_s = 3600;

  Entity full = make_entity(7, EntityKind::Number, "target_temp", "Target temperature");
  full.unit = "\xC2\xB0" "C";
  full.device_class = "temperature";
  full.state_class = "measurement";
  full.entity_category = "config";
  full.icon = "mdi:thermometer";
  full.options = {"eco", "comfort"};
  full.range = Range{5.0f, 30.0f, 0.5f};
  d.entities.push_back(full);

  Entity press = make_entity(8, EntityKind::Event, "press", "Press");
  press.options = {"single", "double", "long"};
  d.entities.push_back(press);

  d.entities.push_back(make_entity(9, EntityKind::BinarySensor, "door", "Door"));
  return d;
}

Description large() {
  Description d;
  d.name = "Large";
  d.model = "L";
  d.sw_version = "1";
  for (uint8_t i = 0; i < 20; ++i) {
    Entity e = make_entity(i, EntityKind::Sensor, "sensor_" + std::to_string(i),
                           "A sensor with a long descriptive name " + std::to_string(i));
    e.unit = "kWh";
    d.entities.push_back(e);
  }
  return d;
}

}  // namespace

TEST(description_hash_is_crc16_ccitt_false) {
  CHECK_EQ(description_hash(check::text("123456789")), 0x29B1);
  CHECK_EQ(description_hash(Bytes()), 0xFFFF);
}

TEST(description_encodes_to_the_spec_layout) {
  Description d;
  d.name = "Kitchen";
  d.model = "K1";
  d.sw_version = "1.0";
  d.expire_after_s = 600;
  Entity temp = make_entity(1, EntityKind::Sensor, "temp", "Temperature");
  temp.unit = "\xC2\xB0" "C";
  temp.device_class = "temperature";
  temp.decimals = 1;
  Entity mode = make_entity(2, EntityKind::Select, "mode", "Mode");
  mode.options = {"low", "high"};
  Entity level = make_entity(3, EntityKind::Number, "level", "Level");
  level.range = Range{0.0f, 100.0f, 0.5f};
  d.entities = {temp, mode, level};

  Bytes expected = cat({
      str("Kitchen"), str("K1"), str("1.0"), check::hex("5802"), {0x03},
      {0x01, 0x01}, str("temp"), str("Temperature"), {0x23}, str("\xC2\xB0" "C"), str("temperature"),
      {0x01}, str("1"),
      {0x02, 0x07}, str("mode"), str("Mode"), {0x20, 0x02}, str("low"), str("high"),
      {0x03, 0x05}, str("level"), str("Level"), {0x40}, check::hex("00000000 0000C842 0000003F"),
  });

  Result<Bytes> encoded = encode(d);
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, expected);
}

TEST(description_round_trips_every_optional_field) {
  Description d = every_field();
  Result<Bytes> encoded = encode(d);
  REQUIRE_OK(encoded);
  Result<Description> decoded = decode_description(*encoded);
  REQUIRE_OK(decoded);
  CHECK(*decoded == d);
  CHECK_EQ(decoded->entities[0].icon.value_or(""), std::string("mdi:thermometer"));
  CHECK_EQ(decoded->entities[0].range->step, 0.5f);
  CHECK(!decoded->entities[2].unit.has_value());
}

TEST(only_a_sensor_has_decimals) {
  Description d;
  d.entities = {make_entity(1, EntityKind::Sensor, "temp", "Temperature")};
  d.entities[0].decimals = 0;
  REQUIRE_OK(encode(d));
  CHECK(*decode_description(*encode(d)) == d);

  d.entities[0].decimals = 10;
  CHECK_ERROR(encode(d), Error::BadValue);
  d.entities[0].decimals = 1;
  d.entities[0].kind = EntityKind::Switch;
  CHECK_ERROR(encode(d), Error::BadValue);

  // A choice of one digit stays a choice
  d.entities[0] = make_entity(1, EntityKind::Select, "mode", "Mode");
  d.entities[0].options = {"1"};
  CHECK(*decode_description(*encode(d)) == d);
}

TEST(decode_accepts_keys_of_32_characters) {
  CHECK(decode_description(description_with({entity(1, 1, std::string(32, 'a'))})).ok());
  CHECK(decode_description(description_with({entity(1, 1, "a_1")})).ok());
}

TEST(decode_rejects_bad_keys) {
  for (std::string key : {std::string(), std::string(33, 'a'), std::string("Temp"),
                          std::string("a-b"), std::string("a b"), std::string("\xC3\xA9")}) {
    CHECK_ERROR(decode_description(description_with({entity(1, 1, key)})), Error::BadKey);
  }
}

TEST(decode_rejects_duplicate_ids_and_keys) {
  CHECK_ERROR(decode_description(description_with({entity(1, 1, "a"), entity(1, 1, "b")})),
              Error::DuplicateId);
  CHECK_ERROR(decode_description(description_with({entity(1, 1, "a"), entity(2, 1, "a")})),
              Error::DuplicateKey);
}

TEST(decode_rejects_event_and_select_without_options) {
  CHECK_ERROR(decode_description(description_with({entity(1, 3, "press")})),
              Error::MissingOptions);
  CHECK_ERROR(decode_description(description_with({entity(1, 7, "mode")})),
              Error::MissingOptions);
  CHECK_ERROR(decode_description(description_with({entity(1, 3, "press", {0x20, 0x00})})),
              Error::MissingOptions);
  CHECK(decode_description(description_with({entity(1, 3, "press", cat({{0x20, 0x01}, str("x")}))}))
            .ok());
}

TEST(decode_rejects_number_without_range) {
  CHECK_ERROR(decode_description(description_with({entity(1, 5, "level")})), Error::MissingRange);
}

TEST(decode_rejects_unknown_kinds_and_field_bits) {
  CHECK_ERROR(decode_description(description_with({entity(1, 0, "a")})), Error::UnknownKind);
  CHECK_ERROR(decode_description(description_with({entity(1, 200, "a")})), Error::UnknownKind);
  // Attributes, which a sensor can't have
  CHECK_ERROR(decode_description(description_with({entity(1, 1, "a", {0x80, 1, 2, 0})})),
              Error::BadAttribute);
}

TEST(decode_rejects_trailing_bytes) {
  Bytes bytes = description_with({entity(1, 1, "a")});
  // After the entities, only the firmware may follow.
  Bytes cut = bytes;
  cut.push_back(1);
  CHECK_ERROR(decode_description(cut), Error::Truncated);
  Bytes nameless = bytes;
  nameless.insert(nameless.end(), 5, 0);
  CHECK_ERROR(decode_description(nameless), Error::TrailingBytes);
  Bytes firmware = bytes;
  for (const uint8_t byte : check::hex("01 61 09000000")) firmware.push_back(byte);
  const Result<Description> updates = decode_description(firmware);
  REQUIRE_OK(updates);
  CHECK(updates->product == "a" && updates->build == 9u);
  CHECK(*encode(*updates) == firmware);
  // What follows the firmware is an extra, and this one has no size
  firmware.push_back(0);
  CHECK_ERROR(decode_description(firmware), Error::Truncated);
}

TEST(hints_are_an_extra) {
  Description description;
  description.entities.resize(2);
  description.entities[0].id = 1;
  description.entities[0].key = "a";
  description.entities[1].id = 2;
  description.entities[1].kind = EntityKind::Text;
  description.entities[1].key = "b";
  description.entities[1].hints = kHintPassword;
  const std::string entities = "00 00 00 0000 02  01 01 01 61 00 00  02 0F 01 62 00 00";
  // Without updates, an empty product and the build 0 hold their place
  Result<Bytes> encoded = encode(description);
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::hex((entities + "00 00000000  01 0200 02 01").c_str()));
  Result<Description> decoded = decode_description(*encoded);
  REQUIRE_OK(decoded);
  CHECK(*decoded == description);

  description.product = "a";
  description.build = 9;
  description.entities[0].hints = kHintDisabled;
  encoded = encode(description);
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::hex((entities + "01 61 09000000  01 0400 01 02 02 01").c_str()));
  decoded = decode_description(*encoded);
  REQUIRE_OK(decoded);
  CHECK(*decoded == description);

  // A device without hints stays readable for every older bridge
  for (Entity& entity : description.entities) entity.hints = 0;
  encoded = encode(description);
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::hex((entities + "01 61 09000000").c_str()));

  // Of an entity that isn't there, and half a hint
  decoded = decode_description(
      check::hex((entities + "00 00000000  01 0300 09 01 01").c_str()));
  REQUIRE_OK(decoded);
  CHECK(decoded->entities[0].hints == 0 && decoded->entities[1].hints == 0);
}

TEST(the_area_is_an_extra) {
  Description description;
  description.entities.resize(1);
  description.entities[0].id = 1;
  description.entities[0].key = "a";
  const std::string plain = "00 00 00 0000 01  01 01 01 61 00 00";
  // A device without an area stays readable for every older bridge
  Result<Bytes> encoded = encode(description);
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::hex(plain.c_str()));

  description.area = "Hall";
  encoded = encode(description);
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::hex((plain + "00 00000000  02 0400 48616c6c").c_str()));
  Result<Description> decoded = decode_description(*encoded);
  REQUIRE_OK(decoded);
  CHECK(*decoded == description);
  CHECK(decoded->area == "Hall");

  // Behind the firmware and the hints
  description.product = "a";
  description.build = 9;
  description.entities[0].hints = kHintDisabled;
  encoded = encode(description);
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded,
           check::hex((plain + "01 61 09000000  01 0200 01 02  02 0400 48616c6c").c_str()));
  decoded = decode_description(*encoded);
  REQUIRE_OK(decoded);
  CHECK(*decoded == description);

  // A device can't send one that is too long, and a bridge that gets one leaves it out
  description.area = std::string(kMaxString + 1, 'a');
  CHECK_ERROR(encode(description), Error::BadString);
  std::string long_area = plain + "00 00000000  02 4000";
  for (size_t i = 0; i < kMaxString + 1; ++i) long_area += " 61";
  decoded = decode_description(check::hex(long_area.c_str()));
  REQUIRE_OK(decoded);
  CHECK(decoded->area.empty());
  description.area = std::string(kMaxString, 'a');
  encoded = encode(description);
  REQUIRE_OK(encoded);
  decoded = decode_description(*encoded);
  REQUIRE_OK(decoded);
  CHECK(decoded->area == description.area);
}

TEST(decode_skips_the_extras_of_a_newer_device) {
  const Bytes plain = description_with({entity(1, 1, "a")});
  const auto with = [&](const char* tail) {
    Bytes bytes = plain;
    for (const uint8_t byte : check::hex(tail)) bytes.push_back(byte);
    return bytes;
  };
  const Result<Description> known = decode_description(plain);
  REQUIRE_OK(known);

  // Two extras behind a firmware: type 126 with three bytes, type 127 with none
  const Result<Description> updates =
      decode_description(with("01 61 09000000  7e 0300 aabbcc  7f 0000"));
  REQUIRE_OK(updates);
  CHECK(updates->product == "a" && updates->build == 9u);
  CHECK(updates->entities == known->entities);

  // A device without updates leaves the product empty and the build 0 in front of them
  const Result<Description> no_updates = decode_description(with("00 00000000  7e 0100 ff"));
  REQUIRE_OK(no_updates);
  CHECK(*no_updates == *known);
  CHECK_ERROR(decode_description(with("00 09000000  01 0100 ff")), Error::TrailingBytes);

  // An extra that is longer than the rest
  CHECK_ERROR(decode_description(with("01 61 09000000  01 0400 aabbcc")), Error::Truncated);
  CHECK_ERROR(decode_description(with("01 61 09000000  01 03")), Error::Truncated);
  // One that the device can't do without
  CHECK_ERROR(decode_description(with("01 61 09000000  80 0000")), Error::Unsupported);
  CHECK_ERROR(decode_description(with("01 61 09000000  01 0000  ff 0100 00")), Error::Unsupported);
  CHECK_ERROR(decode_description(with("01 61 09000000  80 0100")), Error::Truncated);
}

TEST(decode_rejects_every_truncation) {
  Result<Bytes> encoded = encode(every_field());
  REQUIRE_OK(encoded);
  for (size_t n = 0; n < encoded->size(); ++n) {
    CHECK_ERROR(decode_description(ByteView(*encoded).first(n)), Error::Truncated);
  }
}

TEST(decode_rejects_strings_longer_than_63) {
  Bytes bytes = cat({{64}, Bytes(64, 'x'), str("M1"), str("1.0"), check::hex("0000 00")});
  CHECK_ERROR(decode_description(bytes), Error::BadString);
}

TEST(encode_applies_the_same_rules) {
  Description bad_key = every_field();
  bad_key.entities[0].key = "Bad";
  CHECK_ERROR(encode(bad_key), Error::BadKey);

  Description no_options = every_field();
  no_options.entities[1].options.clear();
  CHECK_ERROR(encode(no_options), Error::MissingOptions);

  Description long_name = every_field();
  long_name.name = std::string(64, 'x');
  CHECK_ERROR(encode(long_name), Error::BadString);
}

TEST(split_payloads_fit_one_sealed_frame) {
  Result<Bytes> encoded = encode(large());
  REQUIRE_OK(encoded);
  CHECK(encoded->size() > 2 * kDescribeChunk);

  Result<std::vector<Bytes>> parts = split_description(*encoded);
  REQUIRE_OK(parts);
  size_t count = (encoded->size() + 214) / 215;
  CHECK_EQ(parts->size(), count);
  for (size_t i = 0; i < parts->size(); ++i) {
    CHECK((*parts)[i].size() <= kMaxSealedPayload);
    CHECK_EQ((*parts)[i][0], i);
    CHECK_EQ((*parts)[i][1], count);
  }

  Result<std::vector<Bytes>> single = split_description(check::text("short"));
  REQUIRE_OK(single);
  CHECK_EQ(single->size(), 1u);
  CHECK_EQ((*single)[0], check::hex("00 01 73686F7274"));
}

TEST(split_rejects_more_than_255_parts) {
  CHECK_ERROR(split_description(Bytes(255 * kDescribeChunk + 1, 0)), Error::TooLarge);
}

TEST(assembler_rebuilds_parts_in_any_order_and_ignores_duplicates) {
  Result<Bytes> encoded = encode(large());
  REQUIRE_OK(encoded);
  uint16_t hash = description_hash(*encoded);
  Result<std::vector<Bytes>> parts = split_description(*encoded);
  REQUIRE_OK(parts);
  REQUIRE(parts->size() >= 3);

  std::vector<size_t> order = {0};
  for (size_t i = parts->size() - 1; i > 1; --i) order.push_back(i);
  order.push_back(0);
  order.push_back(parts->size() - 1);

  DescribeAssembler assembler;
  for (size_t i : order) {
    Result<std::optional<Bytes>> step = assembler.add(hash, (*parts)[i]);
    REQUIRE_OK(step);
    CHECK(!step->has_value());
  }
  Result<std::optional<Bytes>> done = assembler.add(hash, (*parts)[1]);
  REQUIRE_OK(done);
  REQUIRE(done->has_value());
  CHECK_EQ(**done, *encoded);

  Result<Description> decoded = decode_description(**done);
  REQUIRE_OK(decoded);
  CHECK(*decoded == large());
}

TEST(assembler_restarts_when_the_hash_changes) {
  Result<Bytes> old_encoded = encode(every_field());
  Result<Bytes> new_encoded = encode(large());
  REQUIRE_OK(old_encoded);
  REQUIRE_OK(new_encoded);
  Result<std::vector<Bytes>> parts = split_description(*new_encoded);
  REQUIRE_OK(parts);
  uint16_t new_hash = description_hash(*new_encoded);

  DescribeAssembler assembler;
  Bytes stale = (*parts)[0];
  stale.back() ^= 0xFF;
  CHECK(assembler.add(description_hash(*old_encoded), stale).ok());

  Result<std::optional<Bytes>> last = Error::BadPart;
  for (const Bytes& part : *parts) last = assembler.add(new_hash, part);
  REQUIRE_OK(last);
  CHECK(last->has_value() && **last == *new_encoded);
}

TEST(assembler_rejects_a_hash_mismatch) {
  Result<Bytes> encoded = encode(large());
  REQUIRE_OK(encoded);
  Result<std::vector<Bytes>> parts = split_description(*encoded);
  REQUIRE_OK(parts);
  uint16_t wrong = static_cast<uint16_t>(description_hash(*encoded) + 1);

  DescribeAssembler assembler;
  Result<std::optional<Bytes>> last = Error::BadPart;
  for (const Bytes& part : *parts) last = assembler.add(wrong, part);
  CHECK_ERROR(last, Error::HashMismatch);
}

TEST(assembler_refuses_more_than_its_maximum_size) {
  Bytes full(kDescribeChunk, 0xAA);
  auto part = [&](uint8_t index, uint8_t count, ByteView chunk) {
    Bytes out = {index, count};
    out.insert(out.end(), chunk.begin(), chunk.end());
    return out;
  };

  DescribeAssembler assembler(2 * kDescribeChunk);
  CHECK_ERROR(assembler.add(1, part(0, 4, full)), Error::TooLarge);

  CHECK(assembler.add(1, part(0, 3, full)).ok());
  CHECK(assembler.add(1, part(1, 3, full)).ok());
  CHECK_ERROR(assembler.add(1, part(2, 3, Bytes(1, 0xAA))), Error::TooLarge);
}

TEST(assembler_rejects_malformed_parts) {
  DescribeAssembler assembler;
  CHECK_ERROR(assembler.add(0, check::hex("00")), Error::Truncated);
  CHECK_ERROR(assembler.add(0, check::hex("00 00 AA")), Error::BadPart);
  CHECK_ERROR(assembler.add(0, check::hex("02 02 AA")), Error::BadPart);
}

TEST(stored_description_has_a_size_an_entity_and_a_key_limit) {
  Description d;
  for (int i = 0; i < 64; ++i) {
    Entity e;
    e.id = static_cast<uint8_t>(i);
    e.key = "k" + std::to_string(i);
    d.entities.push_back(e);
  }
  auto check = [](const Description& description) {
    Result<Bytes> encoded = encode(description);
    return encoded ? check_storable(*encoded, description) : Result<void>(encoded.error());
  };
  CHECK(check(d).ok());

  Description too_many = d;
  too_many.entities.push_back(d.entities[0]);
  too_many.entities.back().id = 64;
  too_many.entities.back().key = "last";
  CHECK_ERROR(check(too_many), Error::TooLarge);

  Description too_long = d;
  for (Entity& e : too_long.entities) e.name = std::string(63, 'n');
  CHECK_ERROR(check(too_long), Error::TooLarge);

  Description reserved = d;
  reserved.entities[5].key = "e2m_rssi";
  CHECK_ERROR(check(reserved), Error::ReservedKey);
  reserved.entities[5].key = "e2m";
  CHECK(check(reserved).ok());
}

TEST(a_firmware_version_has_that_of_the_library_behind_it) {
  const std::string library = std::string("espnow2mqtt ") + kLibraryVersion;
  CHECK_EQ(with_library_version("1.2.0"), "1.2.0 (" + library + ")");
  CHECK_EQ(with_library_version(""), library);
  const std::string longest(kMaxString, '1');
  CHECK_EQ(with_library_version(longest), longest);

  for (const std::string& version : {std::string("1.2.0"), std::string("1.2 (beta)"), std::string(),
                                     longest}) {
    CHECK_EQ(without_library_version(with_library_version(version)), version);
    CHECK_EQ(without_library_version(version), version);  // of an older device
  }
}
