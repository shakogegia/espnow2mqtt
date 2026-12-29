#include "espnow2mqtt/payloads.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace e2m {
namespace {

constexpr bool Ack::*kAckFlags[] = {&Ack::commands_waiting, &Ack::describe_again, &Ack::resync,
                                    &Ack::nudge, &Ack::forgotten, &Ack::update_waiting,
                                    &Ack::wants_signals, &Ack::takes_extras};

constexpr uint8_t kListening = 1 << 0;
constexpr uint8_t kHasConfirm = 1 << 1;
constexpr uint8_t kHasSignals = 1 << 2;
constexpr uint8_t kHasExtras = 1 << 3;

// The types of the extras
constexpr uint8_t kFirstRelay = 1;
constexpr uint8_t kPassesLong = 2;
constexpr uint8_t kStart = 3;
constexpr uint8_t kWakes = 4;
constexpr uint8_t kLogLine = 5;
constexpr uint8_t kIsRelay = 6;

constexpr uint8_t kUnknownYet = 0;
constexpr uint8_t kHasValue = 1;

void write_ack(Writer& w, const Ack& ack) {
  w.u32(ack.in_reply_to);
  uint8_t flags = 0;
  for (size_t bit = 0; bit < std::size(kAckFlags); ++bit) {
    if (ack.*kAckFlags[bit]) flags |= 1 << bit;
  }
  w.u8(flags);
}

Ack read_ack(Reader& r) {
  Ack ack;
  ack.in_reply_to = r.u32();
  uint8_t flags = r.u8();
  for (size_t bit = 0; bit < std::size(kAckFlags); ++bit) {
    ack.*kAckFlags[bit] = flags & (1 << bit);
  }
  return ack;
}

void write_seq(Writer& w, Seq seq) {
  w.u32(seq.epoch);
  w.u32(seq.counter);
}

Seq read_seq(Reader& r) { return Seq{r.u32(), r.u32()}; }

bool valid_name(std::string_view name) {
  return !name.empty() && std::all_of(name.begin(), name.end(), [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
  });
}

Bytes take(Writer&& w) {
  Result<Bytes> bytes = std::move(w).finish();
  return bytes ? std::move(*bytes) : Bytes();
}

Result<void> check_call(const Call& call) {
  if (!valid_id(call.action)) return Error::BadAction;
  if (!call.entity_id.empty() && !valid_id(call.entity_id)) return Error::BadPath;
  return {};
}

}  // namespace

Bytes encode(const Ack& ack) {
  Writer w(kMaxSealedPayload);
  write_ack(w, ack);
  return take(std::move(w));
}

Result<Ack> decode_ack(ByteView payload) {
  Reader r(payload);
  Ack ack = read_ack(r);
  if (Result<void> status = r.finish(); !status) return status.error();
  return ack;
}

Bytes encode(const State& state) {
  constexpr size_t kRoom = kMaxSealedPayload - 6;
  Writer items(kRoom);
  uint8_t count = 0;
  for (const std::optional<std::string>& value : state.values) {
    const size_t size = value ? 2 + value->size() : 1;
    if (count == 255 || items.written().size() + size > kRoom) break;
    items.u8(value ? kHasValue : kUnknownYet);
    if (value) items.str(*value);
    ++count;
  }
  Writer w(kMaxSealedPayload);
  write_ack(w, state.ack);
  w.u8(count);
  w.bytes(items.written());
  return take(std::move(w));
}

Result<State> decode_state(ByteView payload) {
  Reader r(payload);
  State state;
  state.ack = read_ack(r);
  uint8_t count = r.u8();
  for (uint8_t i = 0; i < count && !r.failed(); ++i) {
    uint8_t status = r.u8();
    if (status > kHasValue) return Error::BadValue;
    state.values.push_back(status == kHasValue ? std::optional<std::string>(r.str()) : std::nullopt);
  }
  if (Result<void> status = r.finish(); !status) return status.error();
  return state;
}

Result<Bytes> encode(const Set& set) {
  if (set.items.size() > 255) return Error::TooLarge;
  Writer w(kMaxSealedPayload);
  write_ack(w, set.ack);
  write_seq(w, set.batch);
  write_items(w, set.items);
  return std::move(w).finish();
}

Result<Set> decode_set(ByteView payload) {
  Reader r(payload);
  Set set;
  set.ack = read_ack(r);
  set.batch = read_seq(r);
  Result<std::vector<ReportItem>> items = read_items(r);
  if (!items) return items.error();
  if (Result<void> status = r.finish(); !status) return status.error();
  set.items = std::move(*items);
  return set;
}

Result<Bytes> encode(const Hello& hello) {
  if (hello.paths.size() > 255 || hello.signals.size() > 255) return Error::TooLarge;
  Writer w(kMaxSealedPayload);
  w.u8((hello.listening ? kListening : 0) | (hello.confirm ? kHasConfirm : 0) |
       (hello.signals.empty() ? 0 : kHasSignals) |
       (hello.first_relays.empty() && !hello.is_relay && !hello.passes_long_frames && !hello.wakes &&
                hello.start == StartReason::None && hello.lines.empty()
            ? 0
            : kHasExtras));
  if (hello.confirm) write_seq(w, *hello.confirm);
  w.u8(static_cast<uint8_t>(hello.paths.size()));
  for (const std::string& path : hello.paths) {
    if (!valid_path(path)) return Error::BadPath;
    w.str(path);
  }
  if (!hello.signals.empty()) {
    w.u8(static_cast<uint8_t>(hello.signals.size()));
    for (const HeardDevice& signal : hello.signals) {
      w.bytes(signal.device);
      w.u8(static_cast<uint8_t>(signal.rssi));
    }
  }
  for (const FirstRelay& first : hello.first_relays) {
    w.u8(kFirstRelay);
    w.u8(static_cast<uint8_t>(first.device.size() + first.relay.size()));
    w.bytes(first.device);
    w.bytes(first.relay);
  }
  if (hello.is_relay) {
    w.u8(kIsRelay);
    w.u8(0);
  }
  if (hello.passes_long_frames) {
    w.u8(kPassesLong);
    w.u8(0);
  }
  if (hello.wakes) {
    w.u8(kWakes);
    w.u8(kWakesSize - 2);
    w.u32(hello.wakes->count);
    w.u32(hello.wakes->awake_ms);
  }
  if (hello.start != StartReason::None) {
    w.u8(kStart);
    w.u8(kStartSize - 2);
    w.u8(static_cast<uint8_t>(hello.start));
  }
  for (const LogLine& line : hello.lines) {
    if (line.text.empty() || line.text.size() > kMaxLogText) return Error::TooLarge;
    w.u8(kLogLine);
    w.u8(static_cast<uint8_t>(kLogLineSize - 2 + line.text.size()));
    w.u8(static_cast<uint8_t>(line.level));
    w.bytes(ByteView(reinterpret_cast<const uint8_t*>(line.text.data()), line.text.size()));
  }
  return std::move(w).finish();
}

Result<Hello> decode_hello(ByteView payload) {
  Reader r(payload);
  Hello hello;
  uint8_t flags = r.u8();
  hello.listening = flags & kListening;
  if (flags & kHasConfirm) hello.confirm = read_seq(r);
  uint8_t count = r.u8();
  for (uint8_t i = 0; i < count && !r.failed(); ++i) hello.paths.push_back(r.str());
  if (flags & kHasSignals) {
    count = r.u8();
    for (uint8_t i = 0; i < count && !r.failed(); ++i) {
      HeardDevice& signal = hello.signals.emplace_back();
      for (uint8_t& byte : signal.device) byte = r.u8();
      signal.rssi = static_cast<int8_t>(r.u8());
    }
  }
  while ((flags & kHasExtras) && !r.at_end() && !r.failed()) {
    const uint8_t type = r.u8();
    const uint8_t size = r.u8();
    Reader extra(r.bytes(size));
    if (type == kIsRelay) hello.is_relay = true;
    if (type == kPassesLong) hello.passes_long_frames = true;
    if (type == kWakes) {
      const uint32_t wakes = extra.u32();
      const uint32_t awake_ms = extra.u32();
      if (!extra.failed()) hello.wakes = Wakes{wakes, awake_ms};
    }
    if (type == kStart) {
      const uint8_t reason = extra.u8();
      // A newer device can know more reasons
      const bool known = reason <= static_cast<uint8_t>(StartReason::Other);
      if (!extra.failed()) hello.start = known ? StartReason{reason} : StartReason::Other;
    }
    if (type == kLogLine) {
      const uint8_t level = extra.u8();
      const ByteView text = extra.rest();
      // A newer device can know more levels, which are less bad than these
      const bool known = level >= 1 && level <= static_cast<uint8_t>(LogLevel::Debug);
      if (!text.empty() && text.size() <= kMaxLogText) {
        hello.lines.push_back({known ? LogLevel{level} : LogLevel::Debug,
                               std::string(reinterpret_cast<const char*>(text.data()), text.size())});
      }
      continue;
    }
    if (type != kFirstRelay) continue;  // from a newer device
    const Mac device = extra.array<6>();
    const Mac relay = extra.array<6>();
    if (!extra.failed()) hello.first_relays.push_back({device, relay});
  }
  if (Result<void> status = r.finish(); !status) return status.error();
  if (!std::all_of(hello.paths.begin(), hello.paths.end(), valid_path)) return Error::BadPath;
  return hello;
}

Result<Bytes> encode(const Call& call) {
  if (Result<void> checked = check_call(call); !checked) return checked.error();
  Writer w(kMaxSealedPayload);
  w.str(call.action);
  w.str(call.entity_id);
  w.bytes(ByteView(reinterpret_cast<const uint8_t*>(call.data.data()), call.data.size()));
  return std::move(w).finish();
}

Result<Call> decode_call(ByteView payload) {
  Reader r(payload);
  Call call;
  call.action = r.str();
  call.entity_id = r.str();
  ByteView data = r.rest();
  if (Result<void> status = r.finish(); !status) return status.error();
  call.data.assign(data.begin(), data.end());
  if (Result<void> checked = check_call(call); !checked) return checked.error();
  return call;
}

// 12 bits, 10 bits and 10 bits
uint32_t pack(const DownloadReport& report) {
  return std::min<uint32_t>(report.storing_ms / 100, 0xfff) << 20 |
         std::min<uint32_t>(report.waiting_ms / 100, 0x3ff) << 10 |
         std::min<uint32_t>(report.lost, 0x3ff);
}

DownloadReport unpack_report(uint32_t packed) {
  return {(packed >> 20) * 100, (packed >> 10 & 0x3ff) * 100, packed & 0x3ff};
}

// Without the number of chunks, as older bridges and devices know it
constexpr size_t kShortFetch = 9;

Bytes encode(const Fetch& fetch) {
  Writer w(kMaxSealedPayload);
  w.u8(static_cast<uint8_t>(fetch.step));
  w.u32(fetch.build);
  w.u32(fetch.value);
  if (fetch.chunks != 1 || fetch.ways != 0) w.u8(fetch.chunks);
  if (fetch.ways != 0) w.u8(fetch.ways);
  return take(std::move(w));
}

Result<Fetch> decode_fetch(ByteView payload) {
  Reader r(payload);
  const uint8_t step = r.u8();
  Fetch fetch{static_cast<FetchStep>(step), r.u32(), r.u32()};
  if (payload.size() > kShortFetch) fetch.chunks = r.u8();
  if (payload.size() > kShortFetch + 1) fetch.ways = r.u8();
  if (Result<void> status = r.finish(); !status) return status.error();
  if (step > static_cast<uint8_t>(FetchStep::Failed) || fetch.chunks == 0 ||
      (fetch.ways & ~kAllWays) != 0) {
    return Error::BadValue;
  }
  return fetch;
}

Result<Bytes> encode(const Piece& piece) {
  Writer w(kMaxSealedPayload);
  w.u8(piece.entity_id);
  w.u32(piece.crc);
  w.u32(piece.size);
  w.u32(piece.offset);
  w.bytes(piece.data);
  return std::move(w).finish();
}

Result<Piece> decode_piece(ByteView payload) {
  Reader r(payload);
  Piece piece{r.u8(), r.u32(), r.u32(), r.u32(), {}};
  const ByteView data = r.rest();
  if (Result<void> status = r.finish(); !status) return status.error();
  if (piece.size > kMaxPicture) return Error::TooLarge;
  const bool fits = piece.offset < piece.size && data.size() <= piece.size - piece.offset;
  if (data.size() == 0 || !fits) return Error::BadPart;
  piece.data.assign(data.begin(), data.end());
  return piece;
}

Bytes encode(const Block& block) {
  Writer w(kMaxLongFrame - kHeaderSize - kTagSize);
  write_ack(w, block.ack);
  w.u32(block.offset);
  w.bytes(block.data);
  return take(std::move(w));
}

Result<Block> decode_block(ByteView payload) {
  Reader r(payload);
  Block block;
  block.ack = read_ack(r);
  block.offset = r.u32();
  const ByteView data = r.rest();
  if (Result<void> status = r.finish(); !status) return status.error();
  block.data.assign(data.begin(), data.end());
  return block;
}

bool valid_id(std::string_view id) {
  const size_t dot = id.find('.');
  return dot != id.npos && valid_name(id.substr(0, dot)) && valid_name(id.substr(dot + 1));
}

bool valid_path(std::string_view path) {
  const size_t hash = path.find('#');
  if (hash == path.npos) return valid_id(path);
  const std::string_view attribute = path.substr(hash + 1);
  return valid_id(path.substr(0, hash)) && valid_name(attribute) && attribute != "state";
}

}  // namespace e2m
