#include "check.h"

using namespace e2m;

TEST(writer_lays_out_little_endian_fields) {
  Writer w(64);
  w.u8(0xAB);
  w.u16(0x1234);
  w.u32(0x01020304);
  w.f32(1.0f);
  w.str("ab");
  auto out = std::move(w).finish();
  REQUIRE_OK(out);
  CHECK_EQ(*out, check::hex("AB 3412 04030201 0000803F 02 6162"));
}

TEST(writer_rejects_overflow_and_long_strings) {
  Writer full(2);
  full.u16(1);
  full.u8(2);
  CHECK_ERROR(std::move(full).finish(), Error::TooLarge);

  Writer longest(100);
  longest.str(std::string(63, 'x'));
  CHECK(std::move(longest).finish().ok());

  Writer too_long(100);
  too_long.str(std::string(64, 'x'));
  CHECK_ERROR(std::move(too_long).finish(), Error::BadString);
}

TEST(writer_reserves_no_more_than_its_capacity) {
  Writer w(4);
  w.reserve(1000);
  CHECK(w.written().empty());
  w.u32(1);
  w.u8(2);
  CHECK_ERROR(std::move(w).finish(), Error::TooLarge);
}

TEST(reader_reads_fields_back) {
  Bytes in = check::hex("AB 3412 04030201 0000803F 02 6162");
  Reader r(in);
  CHECK_EQ(r.left(), in.size());
  CHECK_EQ(r.u8(), 0xAB);
  CHECK_EQ(r.left(), in.size() - 1);
  CHECK_EQ(r.u16(), 0x1234);
  CHECK_EQ(r.u32(), 0x01020304u);
  CHECK_EQ(r.f32(), 1.0f);
  CHECK_EQ(r.str(), std::string("ab"));
  CHECK(r.finish().ok());
}

TEST(reader_latches_truncation_and_reports_trailing_bytes) {
  Bytes in = check::hex("0102 03");
  Reader short_read(in);
  short_read.u16();
  CHECK_EQ(short_read.u16(), 0);
  CHECK_EQ(short_read.u8(), 0);
  CHECK_ERROR(short_read.finish(), Error::Truncated);

  Reader partial(in);
  partial.u16();
  CHECK_ERROR(partial.finish(), Error::TrailingBytes);
}

TEST(reader_rejects_string_longer_than_63) {
  Bytes in(65, 'x');
  in[0] = 64;
  Reader r(in);
  CHECK_EQ(r.str(), std::string());
  CHECK_ERROR(r.finish(), Error::BadString);
}
