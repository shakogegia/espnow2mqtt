#include "espnow2mqtt/report.h"

#include "espnow2mqtt/protocol.h"

namespace e2m {
namespace {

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
                 [&](const Attributes& a) {
                   w.u8(static_cast<uint8_t>(a.items().size()));
                   for (const Attributes::Item& item : a.items()) {
                     w.u8(static_cast<uint8_t>(item.attr));
                     w.f32(item.value);
                   }
                 },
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
    case 6: {
      Attributes attributes;
      const uint8_t count = r.u8();
      for (uint8_t i = 0; i < count && !r.failed(); ++i) {
        const Attr attr = static_cast<Attr>(r.u8());
        const float value = r.f32();
        if (!r.failed() && attributes.has(attr)) return Error::BadValue;
        attributes.set(attr, value);
      }
      return Value(std::move(attributes));
    }
  }
  return Error::UnknownTag;
}

}  // namespace

void write_items(Writer& w, const std::vector<ReportItem>& items) {
  w.u8(static_cast<uint8_t>(items.size()));
  for (const ReportItem& item : items) {
    w.u8(item.entity_id);
    write_value(w, item.value);
  }
}

Result<std::vector<ReportItem>> read_items(Reader& r) {
  std::vector<ReportItem> items;
  uint8_t count = r.u8();
  for (uint8_t i = 0; i < count && !r.failed(); ++i) {
    uint8_t entity_id = r.u8();
    Result<Value> value = read_value(r);
    if (!value) return value.error();
    items.push_back(ReportItem{entity_id, std::move(*value)});
  }
  if (Result<void> status = r.status(); !status) return status.error();
  return items;
}

size_t encoded_size(const ReportItem& item) {
  return 2 + std::visit(Overloaded{
                            [](Unknown) -> size_t { return 0; },
                            [](bool) -> size_t { return 1; },
                            [](int32_t) -> size_t { return 4; },
                            [](float) -> size_t { return 4; },
                            [](const std::string& s) -> size_t { return 1 + s.size(); },
                            [](EnumIndex) -> size_t { return 1; },
                            [](const Attributes& a) -> size_t { return 1 + 5 * a.items().size(); },
                        },
                        item.value);
}

Result<Bytes> encode(const Report& report) {
  if (report.items.size() > 255) return Error::TooLarge;
  Writer w(kMaxSealedPayload);
  write_items(w, report.items);
  return std::move(w).finish();
}

Result<Report> decode_report(ByteView payload) {
  Reader r(payload);
  Result<std::vector<ReportItem>> items = read_items(r);
  if (!items) return items.error();
  if (Result<void> status = r.finish(); !status) return status.error();
  return Report{std::move(*items)};
}

}  // namespace e2m
