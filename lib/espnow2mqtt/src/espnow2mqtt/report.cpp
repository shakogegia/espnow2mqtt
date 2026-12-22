#include "espnow2mqtt/report.h"

#include "espnow2mqtt/protocol.h"

namespace e2m {
namespace {

constexpr uint8_t kCommandsWaiting = 1 << 0;
constexpr uint8_t kDescribeAgain = 1 << 1;

template <class... Fs>
struct Overloaded : Fs... {
  using Fs::operator()...;
};
template <class... Fs>
Overloaded(Fs...) -> Overloaded<Fs...>;

void write_value(Writer& w, const Value& value) {
  w.u8(static_cast<uint8_t>(value.index()));
  std::visit(Overloaded{
                 [](Unknown) {},
                 [&](bool b) { w.u8(b ? 1 : 0); },
                 [&](int32_t i) { w.u32(static_cast<uint32_t>(i)); },
                 [&](float f) { w.f32(f); },
                 [&](const std::string& s) { w.str(s); },
                 [&](EnumIndex e) { w.u8(e.index); },
             },
             value);
}

Result<Value> read_value(Reader& r) {
  switch (r.u8()) {
    case 0:
      return Value(Unknown());
    case 1: {
      uint8_t b = r.u8();
      if (b > 1) return Error::BadValue;
      return Value(b == 1);
    }
    case 2:
      return Value(static_cast<int32_t>(r.u32()));
    case 3:
      return Value(r.f32());
    case 4:
      return Value(r.str());
    case 5:
      return Value(EnumIndex{r.u8()});
  }
  return Error::UnknownTag;
}

}  // namespace

Result<Bytes> encode(const Report& report) {
  if (report.items.size() > 255) return Error::TooLarge;
  Writer w(kMaxSealedPayload);
  w.u8(static_cast<uint8_t>(report.items.size()));
  for (const ReportItem& item : report.items) {
    w.u8(item.entity_id);
    write_value(w, item.value);
  }
  return std::move(w).finish();
}

Result<Report> decode_report(ByteView payload) {
  Reader r(payload);
  Report report;
  uint8_t count = r.u8();
  for (uint8_t i = 0; i < count && !r.failed(); ++i) {
    uint8_t entity_id = r.u8();
    Result<Value> value = read_value(r);
    if (!value) return value.error();
    report.items.push_back(ReportItem{entity_id, std::move(*value)});
  }
  if (Result<void> status = r.finish(); !status) return status.error();
  return report;
}

Bytes encode(const Ack& ack) {
  uint32_t n = ack.in_reply_to;
  uint8_t flags = (ack.commands_waiting ? kCommandsWaiting : 0) | (ack.describe_again ? kDescribeAgain : 0);
  return {static_cast<uint8_t>(n), static_cast<uint8_t>(n >> 8), static_cast<uint8_t>(n >> 16),
          static_cast<uint8_t>(n >> 24), flags};
}

Result<Ack> decode_ack(ByteView payload) {
  Reader r(payload);
  Ack ack;
  ack.in_reply_to = r.u32();
  uint8_t flags = r.u8();
  if (Result<void> status = r.finish(); !status) return status.error();
  ack.commands_waiting = flags & kCommandsWaiting;
  ack.describe_again = flags & kDescribeAgain;
  return ack;
}

}  // namespace e2m
