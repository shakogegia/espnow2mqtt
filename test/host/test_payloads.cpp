#include "check.h"
#include "espnow2mqtt/firmware.h"
#include "espnow2mqtt/payloads.h"

using namespace e2m;

namespace {

Ack all_flags(uint32_t in_reply_to) { return Ack{in_reply_to, true, true, true, true, true, true, true, true}; }

// Every shorter payload is Truncated, and one more byte is TrailingBytes.
template <class Decode>
void check_lengths(const Bytes& payload, Decode decode) {
  CHECK(decode(payload).ok());
  for (size_t n = 0; n < payload.size(); ++n) {
    CHECK_ERROR(decode(ByteView(payload).first(n)), Error::Truncated);
  }
  Bytes longer = payload;
  longer.push_back(0);
  CHECK_ERROR(decode(longer), Error::TrailingBytes);
}

}  // namespace

TEST(ack_encodes_to_the_spec_layout) {
  CHECK_EQ(encode(Ack{0x01020304}), check::hex("04030201 00"));
  CHECK_EQ(encode(Ack{0x01020304, true, false, false, false}), check::hex("04030201 01"));
  CHECK_EQ(encode(Ack{0x01020304, false, true, false, false}), check::hex("04030201 02"));
  CHECK_EQ(encode(Ack{0x01020304, false, false, true, false}), check::hex("04030201 04"));
  CHECK_EQ(encode(Ack{0, false, false, false, true}), check::hex("00000000 08"));
  Ack forgotten{0x01020304};
  forgotten.forgotten = true;
  CHECK_EQ(encode(forgotten), check::hex("04030201 10"));
  Ack wants{0x01020304};
  wants.wants_signals = true;
  CHECK_EQ(encode(wants), check::hex("04030201 40"));
  Ack takes{0x01020304};
  takes.takes_extras = true;
  CHECK_EQ(encode(takes), check::hex("04030201 80"));
}

TEST(ack_round_trips) {
  Result<Ack> decoded = decode_ack(encode(all_flags(42)));
  REQUIRE_OK(decoded);
  CHECK(*decoded == all_flags(42));
  check_lengths(encode(all_flags(42)), decode_ack);
}

TEST(state_encodes_known_and_unknown_values) {
  State state{Ack{7}, {std::string("on"), std::nullopt, std::string()}};
  Bytes encoded = encode(state);
  CHECK_EQ(encoded, check::hex("07000000 00 03 01 02 6F6E 00 01 00"));
  Result<State> decoded = decode_state(encoded);
  REQUIRE_OK(decoded);
  CHECK(decoded->ack == state.ack);
  CHECK(decoded->values == state.values);
  check_lengths(encoded, decode_state);
  CHECK_ERROR(decode_state(check::hex("07000000 00 01 02")), Error::BadValue);
}

TEST(state_holds_only_the_leading_values_that_fit) {
  State state;
  for (int i = 0; i < 5; ++i) state.values.push_back(std::string(63, 'a' + i));
  Bytes encoded = encode(state);
  CHECK(encoded.size() <= kMaxSealedPayload);
  Result<State> decoded = decode_state(encoded);
  REQUIRE_OK(decoded);
  REQUIRE(decoded->values.size() == 3);
  CHECK(decoded->values[2] == std::string(63, 'c'));

  state.values.assign(300, std::nullopt);
  decoded = decode_state(encode(state));
  REQUIRE_OK(decoded);
  CHECK_EQ(decoded->values.size(), 211u);
}

TEST(set_encodes_the_batch_id_and_items) {
  Set set{Ack{7, true, false, false, false}, Seq{3, 0x0102}, {{1, 21.5f}, {2, EnumIndex{4}}}};
  Result<Bytes> encoded = encode(set);
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::hex("07000000 01 03000000 02010000 02 01 03 0000AC41 02 05 04"));
  Result<Set> decoded = decode_set(*encoded);
  REQUIRE_OK(decoded);
  CHECK(decoded->ack == set.ack);
  CHECK(decoded->batch == set.batch);
  CHECK(decoded->items == set.items);
  check_lengths(*encoded, decode_set);
}

TEST(set_items_up_to_the_limit_fit_one_frame) {
  Set set;
  size_t size = 0;
  while (size + 6 <= kMaxSetItems) {
    set.items.push_back({static_cast<uint8_t>(set.items.size()), 1.0f});
    size += encoded_size(set.items.back());
  }
  CHECK(encode(set).ok());
  set.items.push_back({99, 1.0f});
  CHECK_ERROR(encode(set), Error::TooLarge);
}

TEST(hello_encodes_to_the_spec_layout) {
  Result<Bytes> empty = encode(Hello{});
  REQUIRE_OK(empty);
  CHECK_EQ(*empty, check::hex("00 00"));

  Hello hello{true, Seq{5, 6}, {"light.a", "light.a#b"}};
  Result<Bytes> encoded = encode(hello);
  REQUIRE_OK(encoded);
  Bytes expected = check::hex("03 05000000 06000000 02 07");
  for (char c : std::string("light.a\x09light.a#b")) expected.push_back(static_cast<uint8_t>(c));
  CHECK_EQ(*encoded, expected);

  Result<Hello> decoded = decode_hello(*encoded);
  REQUIRE_OK(decoded);
  CHECK(decoded->listening);
  CHECK(decoded->confirm == hello.confirm);
  CHECK(decoded->paths == hello.paths);
  check_lengths(*encoded, decode_hello);
}

TEST(hello_has_the_signals_after_the_paths) {
  Hello hello{true, {}, {"light.a"}, {{{1, 2, 3, 4, 5, 6}, -61}, {{6, 5, 4, 3, 2, 1}, -90}}};
  Result<Bytes> encoded = encode(hello);
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::hex("05 01 07 6c696768742e61 02 010203040506 c3 060504030201 a6"));
  Result<Hello> decoded = decode_hello(*encoded);
  REQUIRE_OK(decoded);
  CHECK(decoded->paths == hello.paths);
  CHECK(decoded->signals == hello.signals);
  check_lengths(*encoded, decode_hello);
}

TEST(hello_has_extras_at_the_end) {
  Hello hello{true, {}, {"light.a"}, {{{1, 2, 3, 4, 5, 6}, -61}}, {{{7, 7, 7, 7, 7, 7}, {8, 8, 8, 8, 8, 8}}}};
  Result<Bytes> encoded = encode(hello);
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::hex("0d 01 07 6c696768742e61 01 010203040506 c3 01 0c 070707070707 080808080808"));
  Result<Hello> decoded = decode_hello(*encoded);
  REQUIRE_OK(decoded);
  CHECK(decoded->signals == hello.signals);
  CHECK(decoded->first_relays == hello.first_relays);

  // A newer device can have others, and can add something to this one
  decoded = decode_hello(check::hex("08 00 63 02 ffff 01 0d 070707070707 080808080808 09 62 00"));
  REQUIRE_OK(decoded);
  CHECK(decoded->first_relays == hello.first_relays);
  for (const char* broken : {"08 00 01", "08 00 01 0c 0707", "08 00 63 05 01"}) {
    CHECK(!decode_hello(check::hex(broken)).ok());
  }
  decoded = decode_hello(check::hex("08 00 01 02 0707"));
  REQUIRE_OK(decoded);
  CHECK(decoded->first_relays.empty());
}

TEST(hello_says_if_a_relay_passes_on_long_frames) {
  Hello hello;
  CHECK(!hello.passes_long_frames);
  hello.passes_long_frames = true;
  Result<Bytes> encoded = encode(hello);
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::hex("08 00 02 00"));
  CHECK(decode_hello(*encoded)->passes_long_frames);
}

TEST(hello_says_if_a_device_is_a_relay) {
  Hello hello;
  hello.is_relay = true;
  Result<Bytes> encoded = encode(hello);
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::hex("08 00 06 00"));
  CHECK(decode_hello(*encoded)->is_relay);
  CHECK(!decode_hello(check::hex("08 00 02 00"))->is_relay);
}

TEST(hello_says_how_long_a_device_was_awake) {
  Hello hello;
  hello.wakes = Wakes{258, 100000};
  Result<Bytes> encoded = encode(hello);
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::hex("08 00 04 08 02010000 a0860100"));
  CHECK_EQ(encoded->size(), encode(Hello{})->size() + kWakesSize);
  const std::optional<Wakes> wakes = decode_hello(*encoded)->wakes;
  REQUIRE(wakes.has_value());
  CHECK_EQ(wakes->count, 258u);
  CHECK_EQ(wakes->awake_ms, 100000u);

  CHECK(decode_hello(check::hex("08 00 04 09 02010000 a0860100 07"))->wakes.has_value());
  CHECK(!decode_hello(check::hex("08 00 04 04 02010000"))->wakes.has_value());
}

TEST(hello_says_why_a_device_started) {
  Hello hello;
  hello.start = StartReason::Crash;
  Result<Bytes> encoded = encode(hello);
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::hex("08 00 03 01 04"));
  CHECK_EQ(encoded->size(), encode(Hello{})->size() + kStartSize);
  CHECK(decode_hello(*encoded)->start == StartReason::Crash);
  CHECK(decode_hello(*encode(Hello{}))->start == StartReason::None);

  // A newer device can know more reasons, and say more about one
  CHECK(decode_hello(check::hex("08 00 03 01 2a"))->start == StartReason::Other);
  CHECK(decode_hello(check::hex("08 00 03 02 06 99"))->start == StartReason::Brownout);
  CHECK(decode_hello(check::hex("08 00 03 00"))->start == StartReason::None);
  // Next to the other extras
  hello.wakes = Wakes{3, 900};
  hello.passes_long_frames = true;
  const Result<Hello> all = decode_hello(*encode(hello));
  REQUIRE_OK(all);
  CHECK(all->start == StartReason::Crash && all->wakes && all->passes_long_frames);
}

TEST(hello_carries_lines_of_the_log) {
  Hello hello;
  hello.lines = {{LogLevel::Warning, "hot"}, {LogLevel::Error, "no sensor"}};
  Result<Bytes> encoded = encode(hello);
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::hex("08 00 05 04 02 68 6f 74 05 0a 01 6e 6f 20 73 65 6e 73 6f 72"));
  CHECK_EQ(encoded->size(), encode(Hello{})->size() + 2 * kLogLineSize + 3 + 9);
  const Result<Hello> decoded = decode_hello(*encoded);
  REQUIRE_OK(decoded);
  REQUIRE(decoded->lines.size() == 2);
  CHECK(decoded->lines[0].level == LogLevel::Warning && decoded->lines[0].text == "hot");
  CHECK(decoded->lines[1].level == LogLevel::Error && decoded->lines[1].text == "no sensor");
  CHECK(decode_hello(*encode(Hello{}))->lines.empty());

  // A line has a text, of a length that the bridge can keep
  hello.lines = {{LogLevel::Warning, ""}};
  CHECK(!encode(hello));
  hello.lines = {{LogLevel::Warning, std::string(kMaxLogText + 1, 'a')}};
  CHECK(!encode(hello));
  hello.lines = {{LogLevel::Warning, std::string(kMaxLogText, 'a')}};
  REQUIRE_OK(encode(hello));
  CHECK(decode_hello(*encode(hello))->lines[0].text.size() == kMaxLogText);
  CHECK(decode_hello(check::hex("08 00 05 01 02"))->lines.empty());
  CHECK(decode_hello(check::hex("08 00 05 00"))->lines.empty());
  // A newer device can know more levels
  CHECK(decode_hello(check::hex("08 00 05 02 09 61"))->lines[0].level == LogLevel::Debug);
  CHECK(decode_hello(check::hex("08 00 05 02 00 61"))->lines[0].level == LogLevel::Debug);
  // Next to the other extras
  hello.start = StartReason::Watchdog;
  hello.wakes = Wakes{3, 900};
  const Result<Hello> all = decode_hello(*encode(hello));
  REQUIRE_OK(all);
  CHECK(all->lines.size() == 1 && all->start == StartReason::Watchdog && all->wakes);
}

TEST(hello_refuses_a_path_that_could_change_an_mqtt_topic) {
  for (const char* path : {"light.desk", "light.desk#brightness", "a.b", "sensor.0_x#y_1"}) {
    CHECK(valid_path(path));
  }
  for (const char* path :
       {"", "light", "light.", ".desk", "light.desk#", "light.desk#a#b", "light.desk.x", "light.+",
        "light.#", "light/desk.a", "light.desk/a", "Light.desk", "light.d sk", "light.desk#a/b",
        "light.desk#+", "$SYS.a"}) {
    CHECK(!valid_path(path));
    CHECK_ERROR(encode(Hello{false, std::nullopt, {path}}), Error::BadPath);
    Bytes payload = check::hex("00 01");
    payload.push_back(static_cast<uint8_t>(std::string_view(path).size()));
    for (const char* c = path; *c; ++c) payload.push_back(static_cast<uint8_t>(*c));
    CHECK_ERROR(decode_hello(payload), Error::BadPath);
  }
}

TEST(call_encodes_to_the_spec_layout) {
  Call call{"light.turn_on", "light.a", R"({"x":1})"};
  Result<Bytes> encoded = encode(call);
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::text("\x0Dlight.turn_on\x07light.a{\"x\":1}"));
  Result<Call> decoded = decode_call(*encoded);
  REQUIRE_OK(decoded);
  CHECK_EQ(decoded->action, call.action);
  CHECK_EQ(decoded->entity_id, call.entity_id);
  CHECK_EQ(decoded->data, call.data);

  Result<Call> bare = decode_call(check::text(std::string("\x03" "a.b") + '\0'));
  REQUIRE_OK(bare);
  CHECK(bare->entity_id.empty());
  CHECK(bare->data.empty());
  CHECK_ERROR(decode_call(check::text("\x03" "a.b")), Error::Truncated);
}

TEST(a_download_report_fits_into_a_fetch) {
  DownloadReport report = unpack_report(pack({26350, 1290, 14}));
  CHECK_EQ(report.storing_ms, 26300u);
  CHECK_EQ(report.waiting_ms, 1200u);
  CHECK_EQ(report.lost, 14u);
  report = unpack_report(pack({UINT32_MAX, UINT32_MAX, UINT32_MAX}));
  CHECK_EQ(report.storing_ms, 409500u);
  CHECK_EQ(report.waiting_ms, 102300u);
  CHECK_EQ(report.lost, 1023u);
  CHECK_EQ(pack({}), 0u);
}

// Older bridges refuse a longer one, and older devices send only this
TEST(a_fetch_of_one_chunk_has_no_number_of_chunks) {
  const Bytes one = check::hex("01 04030201 C8000000");
  CHECK_EQ(encode(Fetch{FetchStep::Data, 0x01020304, 200}), one);
  Result<Fetch> decoded = decode_fetch(one);
  REQUIRE_OK(decoded);
  CHECK(decoded->step == FetchStep::Data && decoded->build == 0x01020304 && decoded->value == 200);
  CHECK_EQ(int{decoded->chunks}, 1);

  const Bytes five = check::hex("01 04030201 C8000000 05");
  CHECK_EQ(encode(Fetch{FetchStep::Data, 0x01020304, 200, 5}), five);
  decoded = decode_fetch(five);
  REQUIRE_OK(decoded);
  CHECK_EQ(int{decoded->chunks}, 5);
  CHECK_ERROR(decode_fetch(check::hex("01 04030201 C8000000 00")), Error::BadValue);
}

TEST(a_fetch_says_how_the_data_should_come) {
  const Bytes both = check::hex("01 04030201 C8000000 02 03");
  CHECK_EQ(encode(Fetch{FetchStep::Data, 0x01020304, 200, 2, kLongChunks | kFastRate}), both);
  const Result<Fetch> decoded = decode_fetch(both);
  REQUIRE_OK(decoded);
  CHECK_EQ(int{decoded->chunks}, 2);
  CHECK_EQ(int{decoded->ways}, 3);
  CHECK_EQ(encode(Fetch{FetchStep::Data, 0x01020304, 200, 1, kFastRate}),
           check::hex("01 04030201 C8000000 01 02"));
  CHECK_ERROR(decode_fetch(check::hex("01 04030201 C8000000 02 04")), Error::BadValue);
  CHECK_ERROR(decode_fetch(check::hex("01 04030201 C8000000 02 03 00")), Error::TrailingBytes);

  CHECK_EQ(offer(5, 0), 5u);
  CHECK_EQ(offer(5, kAllWays), 0x305u);
}

TEST(a_block_can_have_1000_bytes) {
  const Bytes encoded = encode(Block{Ack{7}, 2000, Bytes(kLongFirmwareChunk, 0xAA)});
  const Result<Block> decoded = decode_block(encoded);
  REQUIRE_OK(decoded);
  CHECK_EQ(decoded->offset, 2000u);
  CHECK_EQ(decoded->data, Bytes(kLongFirmwareChunk, 0xAA));
}

TEST(a_piece_of_a_picture_encodes_to_the_spec_layout) {
  const Piece piece{3, 0x01020304, 70, 66, check::text("JPEG")};
  Result<Bytes> encoded = encode(piece);
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::hex("03 04030201 46000000 42000000 4A504547"));
  Result<Piece> decoded = decode_piece(*encoded);
  REQUIRE_OK(decoded);
  CHECK(decoded->entity_id == 3 && decoded->crc == piece.crc && decoded->size == 70 && decoded->offset == 66);
  CHECK_EQ(decoded->data, piece.data);
  CHECK(encode(Piece{3, 0, kMaxPicture, 0, Bytes(kPictureChunk)}).ok());
}

TEST(a_piece_must_be_inside_of_its_picture) {
  auto refusal = [](uint32_t size, uint32_t offset, size_t length) {
    return decode_piece(*encode(Piece{1, 0, size, offset, Bytes(length)}));
  };
  CHECK(refusal(kMaxPicture, kMaxPicture - 1, 1).ok());
  CHECK_ERROR(refusal(kMaxPicture + 1, 0, 1), Error::TooLarge);
  CHECK_ERROR(refusal(10, 10, 1), Error::BadPart);
  CHECK_ERROR(refusal(10, 9, 2), Error::BadPart);
  CHECK_ERROR(refusal(10, UINT32_MAX, 2), Error::BadPart);
  CHECK_ERROR(refusal(10, 5, 0), Error::BadPart);
  CHECK_ERROR(refusal(0, 0, 0), Error::BadPart);
  CHECK_ERROR(decode_piece(check::hex("03 04030201 46000000 420000")), Error::Truncated);
}

TEST(call_refuses_bad_names_and_too_much_data) {
  CHECK_ERROR(encode(Call{"turn_on", "", ""}), Error::BadAction);
  CHECK_ERROR(encode(Call{"light.turn_on\"", "", ""}), Error::BadAction);
  CHECK_ERROR(encode(Call{"light.turn_on", "light.desk#x", ""}), Error::BadPath);
  CHECK_ERROR(decode_call(check::text(std::string("\x03" "a b") + '\0')), Error::BadAction);
  CHECK_ERROR(decode_call(check::text("\x03" "a.b\x01x")), Error::BadPath);

  CHECK(encode(Call{"a.b", "", std::string(212, 'x')}).ok());
  CHECK_ERROR(encode(Call{"a.b", "", std::string(213, 'x')}), Error::TooLarge);
}
