#include "check.h"
#include "espnow2mqtt/protocol.h"
#include "espnow2mqtt/replay.h"

using namespace e2m;

namespace {

const Key kKey = {{0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB, 0xCC,
                   0xDD, 0xEE, 0xFF}};
const Mac kOrigin = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};

Header header(PacketType type) {
  return Header{type, kOrigin, Seq{0x01020304, 0x0A0B0C0D}, 0x11121314, 0xBEEF, 2};
}

// Spec layout for header(type): magic "E2", version 1, type, origin, epoch,
// counter, peer_epoch, desc_hash, ttl, all little-endian.
Bytes expected_header(uint8_t type) {
  Bytes out = check::hex("45 32 01");
  out.push_back(type);
  Bytes rest = check::hex("112233445566 04030201 0D0C0B0A 14131211 EFBE 02");
  out.insert(out.end(), rest.begin(), rest.end());
  return out;
}

Bytes sealed_report(ByteView payload) {
  Result<Bytes> frame = seal(kKey, header(PacketType::Report), payload);
  return frame.ok() ? *frame : Bytes();
}

bool same_header(const Header& a, const Header& b) {
  return a.type == b.type && a.origin == b.origin && a.seq == b.seq &&
         a.peer_epoch == b.peer_epoch && a.desc_hash == b.desc_hash && a.ttl == b.ttl;
}

}  // namespace

TEST(packet_types_have_the_spec_direction_and_framing) {
  struct Row {
    PacketType type;
    Direction direction;
    Framing framing;
  };
  const Row spec[] = {
      {PacketType::PairReq, Direction::DeviceToBridge, Framing::Plain},
      {PacketType::PairResp, Direction::BridgeToDevice, Framing::Plain},
      {PacketType::Describe, Direction::DeviceToBridge, Framing::Sealed},
      {PacketType::Report, Direction::DeviceToBridge, Framing::Sealed},
      {PacketType::Hello, Direction::DeviceToBridge, Framing::Sealed},
      {PacketType::Call, Direction::DeviceToBridge, Framing::Sealed},
      {PacketType::State, Direction::BridgeToDevice, Framing::Sealed},
      {PacketType::Set, Direction::BridgeToDevice, Framing::Sealed},
      {PacketType::Ack, Direction::BridgeToDevice, Framing::Sealed},
      {PacketType::CodePairReq, Direction::DeviceToBridge, Framing::Plain},
      {PacketType::CodePairResp, Direction::BridgeToDevice, Framing::Plain},
  };
  for (const Row& row : spec) {
    CHECK_EQ(packet_info(row.type).direction, row.direction);
    CHECK_EQ(packet_info(row.type).framing, row.framing);
  }
}

TEST(plain_frame_is_header_then_payload) {
  Result<Bytes> frame = frame_plain(header(PacketType::PairReq), check::text("hi"));
  REQUIRE_OK(frame);
  Bytes expected = expected_header(1);
  expected.push_back('h');
  expected.push_back('i');
  CHECK_EQ(*frame, expected);

  Result<Packet> packet = open_plain(*frame);
  REQUIRE_OK(packet);
  CHECK(same_header(packet->header, header(PacketType::PairReq)));
  CHECK_EQ(packet->payload, check::text("hi"));
}

// Expected frame built from the spec with Python's cryptography AESCCM:
// nonce 01 | epoch | counter | 00000000, AAD = the first 24 header bytes.
TEST(sealed_frame_matches_an_independently_built_frame) {
  Bytes expected = expected_header(4);
  Bytes sealed = check::hex("88441C216CFB4C75AD7CA821 69444B44BE7D6C24");
  expected.insert(expected.end(), sealed.begin(), sealed.end());
  CHECK_EQ(sealed_report(check::text("hello bridge")), expected);
}

TEST(seal_then_open_round_trips_header_and_payload) {
  Bytes payload = check::text("hello bridge");
  Bytes frame = sealed_report(payload);

  Result<Header> peeked = peek_header(frame);
  REQUIRE_OK(peeked);
  CHECK(same_header(*peeked, header(PacketType::Report)));

  Result<Packet> packet = open(kKey, frame);
  REQUIRE_OK(packet);
  CHECK(same_header(packet->header, header(PacketType::Report)));
  CHECK_EQ(packet->payload, payload);
}

// A frame is made for every packet, on a chip with little memory.
TEST(a_frame_takes_no_more_memory_than_its_bytes) {
  const Bytes payload = check::text("21.5");
  Result<Bytes> sealed = seal(kKey, header(PacketType::Report), payload);
  REQUIRE_OK(sealed);
  CHECK_EQ(sealed->capacity(), sealed->size());
  Result<Bytes> plain = frame_plain(header(PacketType::PairReq), payload);
  REQUIRE_OK(plain);
  CHECK_EQ(plain->capacity(), plain->size());
}

TEST(seal_then_open_round_trips_an_empty_payload) {
  Bytes frame = sealed_report(Bytes());
  CHECK_EQ(frame.size(), kHeaderSize + kTagSize);
  Result<Packet> packet = open(kKey, frame);
  REQUIRE_OK(packet);
  CHECK(packet->payload.empty());
}

TEST(open_rejects_a_flipped_ciphertext_or_tag_byte) {
  Bytes frame = sealed_report(check::text("hello bridge"));
  for (size_t i = kHeaderSize; i < frame.size(); ++i) {
    Bytes bad = frame;
    bad[i] ^= 0x01;
    CHECK_ERROR(open(kKey, bad), Error::AuthFailed);
  }
}

TEST(open_rejects_a_flipped_authenticated_header_byte) {
  Bytes frame = sealed_report(check::text("hello bridge"));
  for (size_t i = 4; i < kAadSize; ++i) {
    Bytes bad = frame;
    bad[i] ^= 0x01;
    CHECK_ERROR(open(kKey, bad), Error::AuthFailed);
  }
}

TEST(open_rejects_a_changed_packet_type) {
  Bytes frame = sealed_report(check::text("hello bridge"));
  Bytes as_hello = frame;
  as_hello[3] = static_cast<uint8_t>(PacketType::Hello);
  CHECK_ERROR(open(kKey, as_hello), Error::AuthFailed);

  Bytes as_state = frame;
  as_state[3] = static_cast<uint8_t>(PacketType::State);
  CHECK_ERROR(open(kKey, as_state), Error::AuthFailed);
}

TEST(open_rejects_the_wrong_key) {
  Bytes frame = sealed_report(check::text("hello bridge"));
  Key other = kKey;
  other.bytes[15] ^= 0x80;
  CHECK_ERROR(open(other, frame), Error::AuthFailed);
}

TEST(lowering_ttl_keeps_the_tag_valid) {
  Bytes frame = sealed_report(check::text("hello bridge"));
  frame[kHeaderSize - 1] = 1;
  Result<Packet> packet = open(kKey, frame);
  REQUIRE_OK(packet);
  CHECK_EQ(packet->header.ttl, 1);
}

TEST(peek_rejects_truncated_frames) {
  Bytes plain = expected_header(1);
  CHECK(peek_header(plain).ok());
  CHECK_ERROR(peek_header(ByteView(plain).first(kHeaderSize - 1)), Error::Truncated);
  CHECK_ERROR(peek_header(Bytes()), Error::Truncated);

  Bytes sealed = sealed_report(Bytes());
  CHECK(peek_header(sealed).ok());
  CHECK_ERROR(peek_header(ByteView(sealed).first(kHeaderSize + kTagSize - 1)), Error::Truncated);
  CHECK_ERROR(open(kKey, ByteView(sealed).first(kHeaderSize + kTagSize - 1)), Error::Truncated);
}

TEST(peek_rejects_bad_magic_version_and_type) {
  Bytes frame = sealed_report(check::text("x"));

  Bytes magic = frame;
  magic[1] = '3';
  CHECK_ERROR(peek_header(magic), Error::BadMagic);

  Bytes version = frame;
  version[2] = 2;
  CHECK_ERROR(peek_header(version), Error::BadVersion);

  for (uint8_t type : {0, 15, 255}) {
    Bytes bad = frame;
    bad[3] = type;
    CHECK_ERROR(peek_header(bad), Error::UnknownType);
  }
}

// Longer ones are only for the firmware of a device that has asked for them
TEST(only_a_block_can_be_longer_than_250_bytes) {
  const size_t most = kMaxLongFrame - kHeaderSize - kTagSize;
  Result<Bytes> largest = seal(kKey, header(PacketType::Block), Bytes(most, 0xAA));
  REQUIRE_OK(largest);
  CHECK_EQ(largest->size(), kMaxLongFrame);
  const Result<Packet> opened = open(kKey, *largest);
  REQUIRE_OK(opened);
  CHECK_EQ(opened->payload, Bytes(most, 0xAA));
  CHECK_ERROR(seal(kKey, header(PacketType::Block), Bytes(most + 1, 0xAA)), Error::TooLarge);
  largest->push_back(0);
  CHECK_ERROR(open(kKey, *largest), Error::TooLarge);
}

TEST(frames_are_limited_to_250_bytes) {
  Result<Bytes> largest = seal(kKey, header(PacketType::Report), Bytes(kMaxSealedPayload, 0xAA));
  REQUIRE_OK(largest);
  CHECK_EQ(largest->size(), kMaxFrame);
  CHECK(open(kKey, *largest).ok());

  CHECK_ERROR(seal(kKey, header(PacketType::Report), Bytes(kMaxSealedPayload + 1, 0xAA)),
              Error::TooLarge);

  Result<Bytes> largest_plain = frame_plain(header(PacketType::PairResp), Bytes(225, 0xAA));
  REQUIRE_OK(largest_plain);
  CHECK_EQ(largest_plain->size(), kMaxFrame);
  CHECK_ERROR(frame_plain(header(PacketType::PairResp), Bytes(226, 0xAA)), Error::TooLarge);

  Bytes oversize = *largest;
  oversize.push_back(0);
  CHECK_ERROR(peek_header(oversize), Error::TooLarge);
  CHECK_ERROR(open(kKey, oversize), Error::TooLarge);
}

TEST(sealed_and_plain_types_cannot_be_mixed) {
  CHECK_ERROR(seal(kKey, header(PacketType::PairReq), Bytes()), Error::WrongFraming);
  CHECK_ERROR(frame_plain(header(PacketType::Report), Bytes()), Error::WrongFraming);

  Result<Bytes> plain = frame_plain(header(PacketType::PairReq), Bytes(16, 0));
  REQUIRE_OK(plain);
  CHECK_ERROR(open(kKey, *plain), Error::WrongFraming);
  CHECK_ERROR(open_plain(sealed_report(Bytes())), Error::WrongFraming);
}

TEST(replay_guard_accepts_only_strictly_greater_seq) {
  ReplayGuard guard;
  CHECK(guard.accept(Seq{1, 0}));
  CHECK(guard.accept(Seq{1, 500}));
  CHECK(!guard.accept(Seq{1, 500}));
  CHECK(!guard.accept(Seq{1, 499}));
  CHECK(!guard.accept(Seq{0, 900}));
  CHECK(guard.accept(Seq{2, 0}));
  CHECK(!guard.accept(Seq{1, 501}));
  CHECK(guard.last() == Seq{2, 0});
}

TEST(seq_counter_stops_instead_of_wrapping) {
  SeqCounter counter(Seq{3, 0xFFFFFFFD});
  Result<Seq> first = counter.next();
  Result<Seq> second = counter.next();
  REQUIRE_OK(first);
  REQUIRE_OK(second);
  CHECK(*first == Seq{3, 0xFFFFFFFD});
  CHECK(*second == Seq{3, 0xFFFFFFFE});
  CHECK_ERROR(counter.next(), Error::OutOfCounters);
  CHECK_ERROR(counter.next(), Error::OutOfCounters);
}

// It is in the byte that isn't signed, so a relay can change it
TEST(protocol_frame_says_if_it_goes_out_in_long_range_mode) {
  Header marked = header(PacketType::Report);
  marked.long_range = true;
  Frame frame{kOrigin, *seal(kKey, marked, Bytes{7}), Rate::Mbit11};
  CHECK_EQ(frame.bytes[kHeaderSize - 1], 0x0A);
  set_long_range(frame, false);
  CHECK_EQ(frame.bytes[kHeaderSize - 1], 0x02);
  set_tries(frame.bytes, 3);
  set_long_range(frame, true);
  set_ttl(frame.bytes, 1);
  const Result<Packet> packet = open(kKey, frame.bytes);
  REQUIRE_OK(packet);
  CHECK(packet->header.long_range);
  CHECK_EQ(packet->header.ttl, 1);
  CHECK_EQ(packet->header.tries, 3);
  CHECK(frame.rate == Rate::Mbit1);  // the mode has only one
}
