// Dates and times, which are texts in the packets and seconds on a device.

#include "check.h"
#include "espnow2mqtt/date_time.h"
#include "espnow2mqtt/discovery.h"
#include "bridge_rig.h"

using namespace e2m;

namespace {

std::string text(EntityKind kind, const char* payload) {
  return date_time_text(kind, payload).value_or("refused");
}

Description with(EntityKind kind) {
  Description d;
  d.name = "Node";
  d.entities = {rig::make_entity(1, kind, "thing", "Thing")};
  return d;
}

}  // namespace

TEST(dates_and_times_have_one_text_each) {
  CHECK_EQ(text(EntityKind::Date, "2028-02-29"), std::string("2028-02-29"));
  CHECK_EQ(text(EntityKind::Time, "07:30:05"), std::string("07:30:05"));
  CHECK_EQ(text(EntityKind::Time, "07:30"), std::string("07:30:00"));
  CHECK_EQ(text(EntityKind::Time, "23:59:59.123456"), std::string("23:59:59"));
  CHECK_EQ(text(EntityKind::DateTime, "2026-12-25T07:30:00Z"), std::string("2026-12-25T07:30:00Z"));
  CHECK_EQ(text(EntityKind::DateTime, "2026-12-31T23:30:00-05:00"), std::string("2027-01-01T04:30:00Z"));
  CHECK_EQ(text(EntityKind::DateTime, "2027-01-01 00:15:00.5+05:30"), std::string("2026-12-31T18:45:00Z"));
}

TEST(what_is_no_date_or_time_is_refused) {
  for (const char* bad : {"", "None", "2026-13-01", "2026-00-01", "2026-02-29", "2100-02-29", "2026-04-31",
                          "2026-1-1", "1969-12-31", "2026-12-25 ", "2026-12-25T07:30:00Z"}) {
    CHECK_EQ(text(EntityKind::Date, bad), std::string("refused"));
  }
  for (const char* bad : {"", "7:30", "24:00:00", "07:60", "07:30:60", "07:30:", "07:30:00.", "07:30:00Z"}) {
    CHECK_EQ(text(EntityKind::Time, bad), std::string("refused"));
  }
  for (const char* bad : {"2026-12-25", "2026-12-25T07:30:00", "2026-12-25T07:30:00+0100",
                          "1970-01-01T00:00:00+01:00", "9999-12-31T23:30:00-01:00", "2026-12-25T07:30:00ZZ"}) {
    CHECK_EQ(text(EntityKind::DateTime, bad), std::string("refused"));
  }
}

TEST(moments_and_seconds_are_the_same) {
  CHECK_EQ(moment_text(0), std::string("1970-01-01T00:00:00Z"));
  CHECK_EQ(moment_text(951782400), std::string("2000-02-29T00:00:00Z"));
  CHECK_EQ(moment_text(1798183800), std::string("2026-12-25T07:30:00Z"));
  CHECK_EQ(moment_text(253402300799), std::string("9999-12-31T23:59:59Z"));
  for (int64_t seconds = 0; seconds < 253402300799; seconds += 86399 * 97) {
    CHECK(parse_moment(moment_text(seconds)) == seconds);
  }
}

TEST(a_date_goes_both_ways) {
  const Description date = with(EntityKind::Date);
  CHECK(bool(check_item(date, {1, std::string("2026-12-25")})));
  CHECK(bool(check_item(date, {1, Unknown()})));
  CHECK_ERROR(check_item(date, {1, std::string("25.12.2026")}), Error::BadValue);
  CHECK_ERROR(check_item(date, {1, 5.0f}), Error::BadValue);
  // Two texts for the same moment would look like a change
  CHECK_ERROR(check_item(with(EntityKind::DateTime), {1, std::string("2026-12-25T07:30:00+00:00")}),
              Error::BadValue);

  Result<Value> command = parse_command(with(EntityKind::DateTime).entities[0], "2026-12-25T08:30:00+01:00");
  REQUIRE_OK(command);
  CHECK(*command == Value(std::string("2026-12-25T07:30:00Z")));
  CHECK_ERROR(parse_command(date.entities[0], "tomorrow"), Error::BadValue);
}
