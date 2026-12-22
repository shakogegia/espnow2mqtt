#include "check.h"
#include "espnow2mqtt/protocol.h"
#include "espnow2mqtt/report.h"

using namespace e2m;

namespace {

Report every_tag() {
  return Report{{
      {1, Unknown()},
      {2, true},
      {3, int32_t(-2)},
      {4, 21.5f},
      {5, std::string("ok")},
      {6, EnumIndex{3}},
  }};
}

}  // namespace

TEST(report_encodes_every_tag_to_the_spec_layout) {
  Result<Bytes> encoded = encode(every_tag());
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::hex("06"
                                "01 00"
                                "02 01 01"
                                "03 02 FEFFFFFF"
                                "04 03 0000AC41"
                                "05 04 02 6F6B"
                                "06 05 03"));
}

TEST(report_round_trips_every_tag) {
  Result<Bytes> encoded = encode(every_tag());
  REQUIRE_OK(encoded);
  Result<Report> decoded = decode_report(*encoded);
  REQUIRE_OK(decoded);
  CHECK(*decoded == every_tag());

  Report empty;
  Result<Bytes> encoded_empty = encode(empty);
  REQUIRE_OK(encoded_empty);
  CHECK_EQ(*encoded_empty, check::hex("00"));
}

TEST(report_decode_rejects_unknown_tags_and_bad_bools) {
  CHECK_ERROR(decode_report(check::hex("01 01 06")), Error::UnknownTag);
  CHECK_ERROR(decode_report(check::hex("01 01 01 02")), Error::BadValue);
}

TEST(report_decode_rejects_every_truncation_and_trailing_bytes) {
  Result<Bytes> encoded = encode(every_tag());
  REQUIRE_OK(encoded);
  for (size_t n = 0; n < encoded->size(); ++n) {
    CHECK_ERROR(decode_report(ByteView(*encoded).first(n)), Error::Truncated);
  }
  Bytes trailing = *encoded;
  trailing.push_back(0);
  CHECK_ERROR(decode_report(trailing), Error::TrailingBytes);
}

TEST(report_must_fit_one_sealed_payload) {
  Report report;
  for (uint8_t i = 0; i < 27; ++i) report.items.push_back({i, std::string("value")});
  Result<Bytes> fits = encode(report);
  REQUIRE_OK(fits);
  CHECK_EQ(fits->size(), 1u + 27 * 8);

  report.items.push_back({27, std::string("value")});
  CHECK_ERROR(encode(report), Error::TooLarge);
}

TEST(ack_encodes_to_the_spec_layout) {
  CHECK_EQ(encode(Ack{0x01020304, false, false}), check::hex("04030201 00"));
  CHECK_EQ(encode(Ack{0x01020304, true, false}), check::hex("04030201 01"));
  CHECK_EQ(encode(Ack{0x01020304, false, true}), check::hex("04030201 02"));
  CHECK_EQ(encode(Ack{0xFFFFFFFF, true, true}), check::hex("FFFFFFFF 03"));
}

TEST(ack_round_trips_and_ignores_reserved_flag_bits) {
  Ack ack{42, true, true};
  Result<Ack> decoded = decode_ack(encode(ack));
  REQUIRE_OK(decoded);
  CHECK(*decoded == ack);

  Result<Ack> reserved = decode_ack(check::hex("2A000000 FD"));
  REQUIRE_OK(reserved);
  CHECK(*reserved == (Ack{42, true, false}));
}

TEST(ack_decode_rejects_wrong_lengths) {
  CHECK_ERROR(decode_ack(check::hex("2A000000")), Error::Truncated);
  CHECK_ERROR(decode_ack(check::hex("2A000000 01 00")), Error::TrailingBytes);
}
