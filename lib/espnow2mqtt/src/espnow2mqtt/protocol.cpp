#include "espnow2mqtt/protocol.h"

#include <algorithm>
#include <iterator>
#include <optional>

#include "espnow2mqtt/crypto.h"

namespace e2m {
namespace {

constexpr size_t kTtlOffset = kHeaderSize - 1;  // the ttl in the low 4 bits, the tries above
constexpr uint8_t kLongRangeBit = 0x08;         // the highest one of the ttl, which is at most 2
constexpr uint8_t kMaxTries = 15;

constexpr std::array<uint8_t, 2> kMagic = {'E', '2'};

constexpr PacketInfo kPacketTypes[] = {
    {PacketType::PairReq, Direction::DeviceToBridge, Framing::Plain},
    {PacketType::PairResp, Direction::BridgeToDevice, Framing::Plain},
    {PacketType::Describe, Direction::DeviceToBridge, Framing::Sealed},
    {PacketType::Report, Direction::DeviceToBridge, Framing::Sealed},
    {PacketType::Hello, Direction::DeviceToBridge, Framing::Sealed},
    {PacketType::Call, Direction::DeviceToBridge, Framing::Sealed},
    {PacketType::State, Direction::BridgeToDevice, Framing::Sealed},
    {PacketType::Set, Direction::BridgeToDevice, Framing::Sealed},
    {PacketType::Ack, Direction::BridgeToDevice, Framing::Sealed},
    {PacketType::Fetch, Direction::DeviceToBridge, Framing::Sealed},
    {PacketType::Block, Direction::BridgeToDevice, Framing::Sealed},
    {PacketType::Picture, Direction::DeviceToBridge, Framing::Sealed},
    {PacketType::CodePairReq, Direction::DeviceToBridge, Framing::Plain},
    {PacketType::CodePairResp, Direction::BridgeToDevice, Framing::Plain},
};

constexpr bool rows_follow_type_values() {
  for (size_t i = 0; i < std::size(kPacketTypes); ++i) {
    if (static_cast<size_t>(kPacketTypes[i].type) != i + 1) return false;
  }
  return true;
}
static_assert(rows_follow_type_values());

std::optional<PacketType> parse_type(uint8_t raw) {
  if (raw < 1 || raw > std::size(kPacketTypes)) return std::nullopt;
  return static_cast<PacketType>(raw);
}

Framing framing(PacketType type) { return packet_info(type).framing; }

size_t max_frame(PacketType type) {
  return type == PacketType::Block ? kMaxLongFrame : kMaxFrame;
}

Nonce nonce_for(const Header& header) {
  Nonce nonce{};
  nonce[0] = static_cast<uint8_t>(packet_info(header.type).direction);
  for (size_t i = 0; i < 4; ++i) {
    nonce[1 + i] = static_cast<uint8_t>(header.seq.epoch >> (8 * i));
    nonce[5 + i] = static_cast<uint8_t>(header.seq.counter >> (8 * i));
  }
  return nonce;
}

void write_header(Writer& w, const Header& header) {
  w.bytes(kMagic);
  w.u8(kProtocolVersion);
  w.u8(static_cast<uint8_t>(header.type));
  w.bytes(header.origin);
  w.u32(header.seq.epoch);
  w.u32(header.seq.counter);
  w.u32(header.peer_epoch);
  w.u16(header.desc_hash);
  w.u8(static_cast<uint8_t>(header.tries << 4 | (header.long_range ? kLongRangeBit : 0) | header.ttl));
}

}  // namespace

const PacketInfo& packet_info(PacketType type) {
  return kPacketTypes[static_cast<size_t>(type) - 1];
}

Result<Header> peek_header(ByteView frame) {
  if (frame.size() < kHeaderSize) return Error::Truncated;
  if (frame.size() > kMaxLongFrame) return Error::TooLarge;
  Reader r(frame);
  if (r.array<2>() != kMagic) return Error::BadMagic;
  if (r.u8() != kProtocolVersion) return Error::BadVersion;
  std::optional<PacketType> type = parse_type(r.u8());
  if (!type) return Error::UnknownType;
  if (frame.size() > max_frame(*type)) return Error::TooLarge;
  Header header{*type, r.array<6>(), {r.u32(), r.u32()}, r.u32(), r.u16(), 0};
  const uint8_t hops = r.u8();
  header.ttl = hops & (kLongRangeBit - 1);
  header.long_range = hops & kLongRangeBit;
  header.tries = hops >> 4;
  if (framing(header.type) == Framing::Sealed && frame.size() < kHeaderSize + kTagSize) {
    return Error::Truncated;
  }
  return header;
}

bool is_other_pair_req(ByteView frame) {
  if (frame.size() < kHeaderSize || frame.size() > kMaxFrame) return false;
  Reader r(frame);
  return r.array<2>() == kMagic && r.u8() != kProtocolVersion &&
         parse_type(r.u8()) == PacketType::PairReq;
}

void set_tries(Bytes& frame, size_t tries) {
  const uint8_t capped = static_cast<uint8_t>(std::min<size_t>(tries, kMaxTries));
  frame[kTtlOffset] = static_cast<uint8_t>(capped << 4 | (frame[kTtlOffset] & 0x0F));
}

void set_relay_rate(Bytes& frame, Rate rate) { set_tries(frame, static_cast<size_t>(rate)); }

Rate relay_rate(const Header& header) {
  if (header.type != PacketType::Block) return Rate::Mbit1;
  return static_cast<Rate>(std::min<size_t>(header.tries, kRates - 1));
}

void set_ttl(Bytes& frame, uint8_t ttl) {
  const uint8_t others = frame[kTtlOffset] & ~(kLongRangeBit - 1);
  frame[kTtlOffset] = static_cast<uint8_t>(others | (ttl & (kLongRangeBit - 1)));
}

void set_long_range(Frame& frame, bool long_range) {
  frame.long_range = long_range;
  if (long_range) frame.rate = Rate::Mbit1;  // the mode has a rate of its own
  uint8_t& hops = frame.bytes[kTtlOffset];
  hops = static_cast<uint8_t>(long_range ? hops | kLongRangeBit : hops & ~kLongRangeBit);
}

Result<Bytes> seal(const Key& key, const Header& header, ByteView payload) {
  if (framing(header.type) != Framing::Sealed) return Error::WrongFraming;
  if (kHeaderSize + payload.size() + kTagSize > max_frame(header.type)) return Error::TooLarge;
  Writer w(max_frame(header.type));
  w.reserve(kHeaderSize + payload.size() + kTagSize);
  write_header(w, header);
  Result<Bytes> sealed = ccm_seal(key, nonce_for(header), w.written().first(kAadSize), payload);
  if (!sealed) return sealed.error();
  w.bytes(*sealed);
  return std::move(w).finish();
}

Result<Packet> open(const Key& key, ByteView frame) {
  Result<Header> header = peek_header(frame);
  if (!header) return header.error();
  if (framing(header->type) != Framing::Sealed) return Error::WrongFraming;
  Result<Bytes> payload =
      ccm_open(key, nonce_for(*header), frame.first(kAadSize), frame.skip(kHeaderSize));
  if (!payload) return payload.error();
  return Packet{*header, std::move(*payload)};
}

Result<Bytes> frame_plain(const Header& header, ByteView payload) {
  if (framing(header.type) != Framing::Plain) return Error::WrongFraming;
  if (payload.size() > kMaxPlainPayload) return Error::TooLarge;
  Writer w(kMaxFrame);
  w.reserve(kHeaderSize + payload.size());
  write_header(w, header);
  w.bytes(payload);
  return std::move(w).finish();
}

Result<Packet> open_plain(ByteView frame) {
  Result<Header> header = peek_header(frame);
  if (!header) return header.error();
  if (framing(header->type) != Framing::Plain) return Error::WrongFraming;
  ByteView payload = frame.skip(kHeaderSize);
  return Packet{*header, Bytes(payload.begin(), payload.end())};
}

}  // namespace e2m
