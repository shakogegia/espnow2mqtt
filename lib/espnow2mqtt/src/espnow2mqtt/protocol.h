#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "espnow2mqtt/bytes.h"
#include "espnow2mqtt/error.h"

namespace e2m {

inline constexpr char kLibraryVersion[] = "0.43.0";

constexpr uint8_t kProtocolVersion = 1;
constexpr size_t kMaxFrame = 250;
// Only a Block can be longer than that, and only if the device has asked for it. An ESP8266
// can't receive it, nor an ESP32 with ESP-IDF before 5.4. This is 1000 bytes of a firmware.
constexpr size_t kMaxLongFrame = 1042;
constexpr size_t kHeaderSize = 25;
constexpr size_t kAadSize = 24;
constexpr size_t kTagSize = 8;
constexpr size_t kMaxSealedPayload = kMaxFrame - kHeaderSize - kTagSize;
constexpr size_t kMaxPlainPayload = kMaxFrame - kHeaderSize;
constexpr uint8_t kTtl = 2;
// How often a device sends a packet on the bridge's last channel before it
// searches the others.
constexpr uint8_t kKnownChannelSends = 4;
// What a device sends with when nobody hears it at full power, which is about 20 dBm.
constexpr float kLowPowerDbm = 8.5f;

using Mac = std::array<uint8_t, 6>;
constexpr Mac kBroadcast = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// A device stops resending a frame this long after it first sent it. A bridge
// that just booted stays silent for the same time. So a device never gets a
// resync for a frame that the bridge's previous boot already used, and sends
// no event twice.
constexpr uint32_t kRequestLifetimeMs = 3000;

struct Key {
  std::array<uint8_t, 16> bytes;
};

enum class PacketType : uint8_t {
  PairReq = 1,
  PairResp = 2,
  Describe = 3,
  Report = 4,
  Hello = 5,
  Call = 6,
  State = 7,
  Set = 8,
  Ack = 9,
  Fetch = 10,
  Block = 11,
  Picture = 12,
  CodePairReq = 13,
  CodePairResp = 14,
};

enum class Direction : uint8_t { DeviceToBridge = 1, BridgeToDevice = 2 };

enum class Framing : uint8_t { Plain, Sealed };

struct PacketInfo {
  PacketType type;
  Direction direction;
  Framing framing;
};

const PacketInfo& packet_info(PacketType type);

struct Seq {
  uint32_t epoch = 0;
  uint32_t counter = 0;
};

inline bool operator==(Seq a, Seq b) { return a.epoch == b.epoch && a.counter == b.counter; }
inline bool operator<(Seq a, Seq b) {
  return a.epoch < b.epoch || (a.epoch == b.epoch && a.counter < b.counter);
}

struct Header {
  PacketType type;
  Mac origin;
  Seq seq;
  uint32_t peer_epoch;  // the receiver's newest epoch that the sender knows, 0 for none
  uint16_t desc_hash;
  uint8_t ttl;
  // How often a device sent the packet before, at most 15. In a PairReq or a
  // CodePairReq, 1 for low power.
  uint8_t tries = 0;
  // Sent in Espressif's Long Range mode. Each radio on the way writes it for itself.
  bool long_range = false;
};

struct Packet {
  Header header;
  Bytes payload;
};

// A frame to send, and the MAC address of the radio that it goes to.
// How fast a frame goes out. A lower rate reaches farther, and the lowest is the usual one.
enum class Rate : uint8_t { Mbit1, Mbit5, Mbit11 };
inline constexpr size_t kRates = 3;

struct Frame {
  Mac to;
  Bytes bytes;
  Rate rate = Rate::Mbit1;
  // How often to send it again if the receiver's radio doesn't confirm it
  uint8_t repeats = 0;
  // In Espressif's Long Range mode, which has a rate of its own. Set it with set_long_range().
  bool long_range = false;
};

// Parses and checks the header without authenticating it.
Result<Header> peek_header(ByteView frame);
// A request to pair with another protocol version. The magic, the version and the
// type are at the same place in every version, and nothing else has to be.
bool is_other_pair_req(ByteView frame);

// Marks a whole frame as sent that often before. Like the ttl, it isn't signed.
void set_tries(Bytes& frame, size_t tries);
void set_ttl(Bytes& frame, uint8_t ttl);
// How the frame goes out. It also says so itself, because not every radio tells how a frame came.
void set_long_range(Frame& frame, bool long_range);
// For a Block. It has no tries, so the rate for the relays is in their place.
void set_relay_rate(Bytes& frame, Rate rate);
Rate relay_rate(const Header& header);
// Marks a PairReq or a CodePairReq as sent with kLowPowerDbm at most.
inline void mark_low_power(Bytes& frame, bool low_power) { set_tries(frame, low_power ? 1 : 0); }

Result<Bytes> seal(const Key& key, const Header& header, ByteView payload);
Result<Packet> open(const Key& key, ByteView frame);

Result<Bytes> frame_plain(const Header& header, ByteView payload);
Result<Packet> open_plain(ByteView frame);

}  // namespace e2m
