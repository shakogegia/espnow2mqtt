#include "espnow2mqtt/date_time.h"

#include <cstdio>

namespace e2m {
namespace {

constexpr int64_t kDay = 24 * 60 * 60;

struct Date {
  int year;
  int month;
  int day;
};

// Reads a text from its start, piece by piece.
class Scanner {
 public:
  explicit Scanner(std::string_view text) : text_(text) {}

  // A number with exactly this many digits.
  bool digits(size_t count, int& out) {
    if (text_.size() < count) return false;
    out = 0;
    for (char c : text_.substr(0, count)) {
      if (c < '0' || c > '9') return false;
      out = out * 10 + (c - '0');
    }
    text_.remove_prefix(count);
    return true;
  }

  bool skip(char c) {
    if (text_.empty() || text_.front() != c) return false;
    text_.remove_prefix(1);
    return true;
  }

  bool done() const { return text_.empty(); }

 private:
  std::string_view text_;
};

int days_in(int year, int month) {
  constexpr int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
  return month == 2 && leap ? 29 : kDays[month - 1];
}

// Days since 1970-01-01. The year starts in March here, so a leap day is at its end.
int64_t days_of(const Date& date) {
  const int year = date.month <= 2 ? date.year - 1 : date.year;
  const int month = (date.month + 9) % 12;
  return int64_t{365} * year + year / 4 - year / 100 + year / 400 + (153 * month + 2) / 5 +
         date.day - 1 - 719468;
}

Date date_of(int64_t days) {
  int year = static_cast<int>(1970 + days / 366);
  while (days_of({year + 1, 1, 1}) <= days) ++year;
  int month = 12;
  while (days_of({year, month, 1}) > days) --month;
  return {year, month, static_cast<int>(days - days_of({year, month, 1})) + 1};
}

bool read_date(Scanner& in, Date& date) {
  return in.digits(4, date.year) && in.skip('-') && in.digits(2, date.month) && in.skip('-') &&
         in.digits(2, date.day) && date.year >= 1970 && date.month >= 1 && date.month <= 12 &&
         date.day >= 1 && date.day <= days_in(date.year, date.month);
}

// In seconds since midnight.
bool read_time(Scanner& in, int& time) {
  int hour = 0;
  int minute = 0;
  int second = 0;
  if (!in.digits(2, hour) || !in.skip(':') || !in.digits(2, minute)) return false;
  if (in.skip(':')) {
    if (!in.digits(2, second)) return false;
    int part = 0;
    if (in.skip('.') && !in.digits(1, part)) return false;
    while (in.digits(1, part)) {
    }
  }
  time = (hour * 60 + minute) * 60 + second;
  return hour < 24 && minute < 60 && second < 60;
}

// Ahead of UTC, in seconds.
bool read_zone(Scanner& in, int& zone) {
  zone = 0;
  if (in.skip('Z')) return true;
  const int sign = in.skip('-') ? -1 : 1;
  if (sign > 0 && !in.skip('+')) return false;
  if (!read_time(in, zone)) return false;
  zone *= sign;
  return true;
}

std::string date_text(const Date& date) {
  char buf[40];
  std::snprintf(buf, sizeof buf, "%04d-%02d-%02d", date.year, date.month, date.day);
  return buf;
}

std::string time_text(int time) {
  char buf[40];
  std::snprintf(buf, sizeof buf, "%02d:%02d:%02d", time / 3600, time / 60 % 60, time % 60);
  return buf;
}

}  // namespace

std::string moment_text(int64_t seconds) {
  return date_text(date_of(seconds / kDay)) + "T" + time_text(static_cast<int>(seconds % kDay)) +
         "Z";
}

std::optional<int64_t> parse_moment(std::string_view text) {
  Scanner in(text);
  Date date{};
  int time = 0;
  int zone = 0;
  if (!read_date(in, date) || !(in.skip('T') || in.skip(' ')) || !read_time(in, time) ||
      !read_zone(in, zone) || !in.done()) {
    return std::nullopt;
  }
  const int64_t seconds = days_of(date) * kDay + time - zone;
  // It can cross into another year
  if (seconds < 0 || seconds >= days_of({10000, 1, 1}) * kDay) return std::nullopt;
  return seconds;
}

std::optional<std::string> date_time_text(EntityKind kind, std::string_view text) {
  Scanner in(text);
  if (kind == EntityKind::Date) {
    Date date{};
    if (!read_date(in, date) || !in.done()) return std::nullopt;
    return date_text(date);
  }
  if (kind == EntityKind::Time) {
    int time = 0;
    if (!read_time(in, time) || !in.done()) return std::nullopt;
    return time_text(time);
  }
  const std::optional<int64_t> seconds = parse_moment(text);
  if (!seconds) return std::nullopt;
  return moment_text(*seconds);
}

}  // namespace e2m
