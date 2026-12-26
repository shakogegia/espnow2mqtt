#include "espnow2mqtt/report.h"

#include <utility>

#include "espnow2mqtt/payloads.h"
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
                 [&](const Part& part) {
                   w.u8(part.index);
                   w.u8(part.count);
                   w.u8(static_cast<uint8_t>(part.data.size()));
                   w.bytes(part.data);  // fails if the size has more than 8 bits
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
    case 7: {
      Part part;
      part.index = r.u8();
      part.count = r.u8();
      const ByteView data = r.bytes(r.u8());
      part.data.assign(data.begin(), data.end());
      return Value(std::move(part));
    }
  }
  return Error::UnknownTag;
}

// The rest of a Set around one item with a part.
static_assert(kPartSize + 5 <= kMaxSetItems);

}  // namespace

Result<std::vector<Part>> split(ByteView content) {
  if (content.empty()) return Error::BadValue;
  if (content.size() > kMaxContent) return Error::TooLarge;
  const size_t count = (content.size() + kPartSize - 1) / kPartSize;
  std::vector<Part> parts;
  for (size_t i = 0; i < count; ++i) {
    const ByteView data = content.skip(i * kPartSize).first(kPartSize);
    parts.push_back(Part{static_cast<uint8_t>(i), static_cast<uint8_t>(count),
                         Bytes(data.begin(), data.end())});
  }
  return parts;
}

std::optional<Part> PartAssembler::add(uint8_t entity_id, const Part& part) {
  if (part.index == 0) {
    entity_id_ = entity_id;
    count_ = part.count;
    next_ = 0;
    content_.clear();
  }
  // Without the limit, a device could fill the memory of the bridge
  if (part.index != next_ || part.count != count_ || part.count > kMaxParts ||
      entity_id != entity_id_) {
    next_ = 0;
    content_ = {};
    return std::nullopt;
  }
  content_.insert(content_.end(), part.data.begin(), part.data.end());
  if (++next_ < part.count) return std::nullopt;
  next_ = 0;
  return Part{0, 1, std::exchange(content_, {})};
}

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
                            [](const Part& part) -> size_t { return 3 + part.data.size(); },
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
