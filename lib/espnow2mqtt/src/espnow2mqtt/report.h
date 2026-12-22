#pragma once

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

#include "espnow2mqtt/bytes.h"

namespace e2m {

using Unknown = std::monostate;

// An index into the entity's options.
struct EnumIndex {
  uint8_t index = 0;
};

inline bool operator==(EnumIndex a, EnumIndex b) { return a.index == b.index; }

// The alternative's index is its wire tag: Unknown 0, Bool 1, I32 2, F32 3,
// Str 4, Enum 5.
using Value = std::variant<Unknown, bool, int32_t, float, std::string, EnumIndex>;

struct ReportItem {
  uint8_t entity_id = 0;
  Value value;
};

inline bool operator==(const ReportItem& a, const ReportItem& b) {
  return a.entity_id == b.entity_id && a.value == b.value;
}

struct Report {
  std::vector<ReportItem> items;
};

inline bool operator==(const Report& a, const Report& b) { return a.items == b.items; }

Result<Bytes> encode(const Report& report);
Result<Report> decode_report(ByteView payload);

struct Ack {
  uint32_t in_reply_to = 0;
  bool commands_waiting = false;
  bool describe_again = false;
};

inline bool operator==(const Ack& a, const Ack& b) {
  return a.in_reply_to == b.in_reply_to && a.commands_waiting == b.commands_waiting &&
         a.describe_again == b.describe_again;
}

Bytes encode(const Ack& ack);
Result<Ack> decode_ack(ByteView payload);

}  // namespace e2m
