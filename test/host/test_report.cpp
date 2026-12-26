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
      {7, Part{1, 2, {0xAB, 0xCD}}},
  }};
}

}  // namespace

TEST(report_encodes_every_tag_to_the_spec_layout) {
  Result<Bytes> encoded = encode(every_tag());
  REQUIRE_OK(encoded);
  CHECK_EQ(*encoded, check::hex("07"
                                "01 00"
                                "02 01 01"
                                "03 02 FEFFFFFF"
                                "04 03 0000AC41"
                                "05 04 02 6F6B"
                                "06 05 03"
                                "07 07 01 02 02 ABCD"));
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

TEST(report_item_size_matches_its_encoding) {
  for (const ReportItem& item : every_tag().items) {
    Result<Bytes> encoded = encode(Report{{item}});
    REQUIRE_OK(encoded);
    CHECK_EQ(encoded_size(item), encoded->size() - 1);
  }
}

TEST(report_decode_rejects_unknown_tags_and_bad_bools) {
  CHECK_ERROR(decode_report(check::hex("01 01 08")), Error::UnknownTag);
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

TEST(a_long_content_travels_in_parts) {
  Bytes content(2 * kPartSize + 1);
  for (size_t i = 0; i < content.size(); ++i) content[i] = static_cast<uint8_t>(i * 7);
  const Result<std::vector<Part>> parts = split(content);
  REQUIRE_OK(parts);
  REQUIRE(parts->size() == 3);
  PartAssembler assembler;
  // What came before is of no use, and a second part 0 starts again
  CHECK(!assembler.add(4, (*parts)[1]));
  CHECK(!assembler.add(4, (*parts)[2]));
  CHECK(!assembler.add(4, (*parts)[0]));
  CHECK(!assembler.add(4, (*parts)[0]));
  CHECK(!assembler.add(4, (*parts)[1]));
  const std::optional<Part> whole = assembler.add(4, (*parts)[2]);
  REQUIRE(whole.has_value());
  CHECK(*whole == (Part{0, 1, content}));
  // Not without the one in the middle, nor with that of another entity
  assembler.add(4, (*parts)[0]);
  CHECK(!assembler.add(4, (*parts)[2]));
  assembler.add(4, (*parts)[0]);
  CHECK(!assembler.add(5, (*parts)[1]));
  CHECK(!assembler.add(4, (*parts)[2]));
}

TEST(parts_of_different_contents_do_not_fit) {
  PartAssembler assembler;
  CHECK(!assembler.add(4, Part{0, 2, Bytes{1}}));
  CHECK(!assembler.add(4, Part{1, 3, Bytes{2}}));
  CHECK(!assembler.add(4, Part{2, 3, Bytes{3}}));
}

TEST(a_content_has_a_limit) {
  PartAssembler assembler;
  for (uint8_t i = 0; i <= kMaxParts; ++i) {
    CHECK(!assembler.add(4, Part{i, kMaxParts + 1, Bytes(kPartSize)}));
  }

  CHECK_EQ(split(Bytes(kPartSize))->size(), 1u);
  CHECK_EQ(split(Bytes(kPartSize + 1))->size(), 2u);
  CHECK_EQ(split(Bytes(kMaxContent))->size(), kMaxParts);
  CHECK_ERROR(split(Bytes(kMaxContent + 1)), Error::TooLarge);
  CHECK_ERROR(split(Bytes()), Error::BadValue);
}
