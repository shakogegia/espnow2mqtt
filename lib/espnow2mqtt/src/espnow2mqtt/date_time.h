#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "espnow2mqtt/description.h"

namespace e2m {

inline bool is_date_or_time(EntityKind kind) {
  return kind == EntityKind::Date || kind == EntityKind::Time || kind == EntityKind::DateTime;
}

// The text that such an entity has as its value: 2026-12-25, 07:30:00 or, always in UTC,
// 2026-12-25T07:30:00Z. Also reads a time without seconds or with parts of one, and a
// moment in another time zone. Nothing if it isn't one, or is before 1970.
std::optional<std::string> date_time_text(EntityKind kind, std::string_view text);

// Between a moment and the seconds since 1970 in UTC.
std::string moment_text(int64_t seconds);
std::optional<int64_t> parse_moment(std::string_view text);

}  // namespace e2m
