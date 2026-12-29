#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "espnow2mqtt/bytes.h"
#include "espnow2mqtt/protocol.h"
#include "espnow2mqtt/report.h"

namespace e2m {

// The start of every sealed packet from the bridge. An Ack packet is just this.
struct Ack {
  uint32_t in_reply_to = 0;
  bool commands_waiting = false;
  bool describe_again = false;
  bool resync = false;  // the bridge did not use the packet: seal it again with the new epoch
  bool nudge = false;   // answers nothing, asks a listening device for a Hello
  bool forgotten = false;  // the bridge deleted the device, which should drop its key
  bool update_waiting = false;  // the user wants the device to fetch a firmware
  bool wants_signals = false;   // a Hello may have signals, which older bridges refuse
  bool takes_extras = false;    // and the same for its extras, of which it skips unknown ones
};

inline bool operator==(const Ack& a, const Ack& b) {
  return a.in_reply_to == b.in_reply_to && a.commands_waiting == b.commands_waiting &&
         a.describe_again == b.describe_again && a.resync == b.resync && a.nudge == b.nudge &&
         a.forgotten == b.forgotten && a.update_waiting == b.update_waiting &&
         a.wants_signals == b.wants_signals && a.takes_extras == b.takes_extras;
}

Bytes encode(const Ack& ack);
Result<Ack> decode_ack(ByteView payload);

// One value of at most kMaxString bytes per path of the Hello, in the same
// order. nullopt means that the bridge doesn't know the state yet.
struct State {
  Ack ack;
  std::vector<std::optional<std::string>> values;
};

// Writes as many leading values as fit. The device asks again for the rest.
Bytes encode(const State& state);
Result<State> decode_state(ByteView payload);

struct Set {
  Ack ack;
  Seq batch;  // stays the same until the device confirms it
  std::vector<ReportItem> items;
};

constexpr size_t kMaxSetItems = kMaxSealedPayload - 14;  // bytes, for the items alone

Result<Bytes> encode(const Set& set);
Result<Set> decode_set(ByteView payload);

// How well a relay hears a device.
struct HeardDevice {
  Mac device{};
  int8_t rssi = 0;  // in dBm
};

inline bool operator==(const HeardDevice& a, const HeardDevice& b) {
  return a.device == b.device && a.rssi == b.rssi;
}

constexpr size_t kSignalSize = 7;  // bytes in a Hello, after one byte for their number

// The relay that handed a packet of a device to this one, which passed it on to the bridge.
struct FirstRelay {
  Mac device{};
  Mac relay{};
};

inline bool operator==(const FirstRelay& a, const FirstRelay& b) {
  return a.device == b.device && a.relay == b.relay;
}

// What a device on a battery has done since it got power, to tell how long the battery lasts
struct Wakes {
  uint32_t count = 0;     // wakes from deep sleep that are over
  uint32_t awake_ms = 0;  // in all of them
};

// Why a device started, unless it woke from deep sleep. None is for nothing to tell.
enum class StartReason : uint8_t {
  None = 0,
  Power = 1,     // it got power
  Reset = 2,     // its reset pin or button
  Restart = 3,   // its own program asked for it, such as after an update
  Crash = 4,
  Watchdog = 5,  // its program hung
  Brownout = 6,  // the supply voltage fell too low
  Other = 7,     // the chip gives a reason that isn't one of these
};

// How bad a line of the device's log is
enum class LogLevel : uint8_t { Error = 1, Warning = 2, Info = 3, Debug = 4 };

// A line of the device's log, for somebody who can't connect a cable to it
struct LogLine {
  LogLevel level = LogLevel::Warning;
  std::string text{};  // UTF-8, 1 to kMaxLogText bytes
};

constexpr size_t kMaxLogText = 120;
constexpr size_t kLogLineSize = 3;  // in a Hello, without its text

// Bytes in a Hello, as one of its extras
constexpr size_t kFirstRelaySize = 14;
constexpr size_t kStartSize = 3;
constexpr size_t kWakesSize = 10;
constexpr size_t kPassesLongSize = 2;
constexpr size_t kIsRelaySize = 2;

struct Hello {
  bool listening = false;
  std::optional<Seq> confirm;       // the batch that the device has applied
  std::vector<std::string> paths;  // the Home Assistant states that it wants
  std::vector<HeardDevice> signals{};   // only if the bridge wants them
  std::vector<FirstRelay> first_relays{};  // only if it takes extras
  bool is_relay = false;                   // the same
  bool passes_long_frames = false;         // the same. A relay can pass them on
  std::optional<Wakes> wakes{};            // the same
  StartReason start = StartReason::None;   // the same. Why the device started, said once
  std::vector<LogLine> lines{};            // the same. Warnings and errors of its log
};

Result<Bytes> encode(const Hello& hello);
Result<Hello> decode_hello(ByteView payload);

struct Call {
  std::string action{};
  std::string entity_id{};  // may be empty
  std::string data{};       // the JSON text of an object, may be empty
};

Result<Bytes> encode(const Call& call);
Result<Call> decode_call(ByteView payload);

// The steps of an update, in this order. Every one of them has an answer, so the
// device can take its time in between.
enum class FetchStep : uint8_t {
  Manifest,  // which firmware is it? The bridge answers with a Block
  Data,      // value is an offset in the firmware. The bridge answers with a Block
  Done,      // the device now restarts with the new firmware. value is a DownloadReport
  Failed,    // value is an UpdateProblem
};

// Faster ways to send the data, for a Fetch that asks for them. With the manifest, the bridge
// says which ones it can use.
constexpr uint8_t kLongChunks = 1;  // in chunks of kLongFirmwareChunk
constexpr uint8_t kFastRate = 2;    // see Frame::fast
constexpr uint8_t kAllWays = kLongChunks | kFastRate;
// Only in an offer: the bridge can use them through a relay too.
constexpr uint8_t kThroughRelay = 4;

struct Fetch {
  FetchStep step = FetchStep::Manifest;
  uint32_t build = 0;  // of the firmware, 0 for Manifest
  uint32_t value = 0;
  uint8_t chunks = 1;  // how many Blocks the device wants, only for Data
  uint8_t ways = 0;    // how they should come
};

// Why a download took as long as it did. pack() makes it fit into value, in steps of 100 ms and
// not above what has room. Older devices say 0.
struct DownloadReport {
  uint32_t storing_ms = 0;  // in the flash
  uint32_t waiting_ms = 0;  // for data that the bridge didn't have yet
  uint32_t lost = 0;        // answers that didn't come, or not completely
};

// How the bridge sent a firmware. It counts this itself.
struct Delivery {
  uint32_t size = 0;                        // of the firmware
  std::array<uint32_t, kAllWays + 1> answers{};  // with data, by Fetch::ways
  // That the radio of the device or the relay confirmed, by Rate, and those that it didn't
  std::array<uint32_t, kRates> packets{};
  uint32_t unconfirmed = 0;
  uint32_t again = 0;    // answers with data that the bridge had sent already
  uint32_t relayed = 0;  // answers with data through a relay
  uint64_t radio_us = 0;     // that all packets took
};

uint32_t pack(const DownloadReport& report);
DownloadReport unpack_report(uint32_t packed);

Bytes encode(const Fetch& fetch);
Result<Fetch> decode_fetch(ByteView payload);

// The next piece of a picture. The bridge passes it on and doesn't keep it.
struct Piece {
  uint8_t entity_id = 0;
  uint32_t crc = 0;     // CRC-32 of the whole picture
  uint32_t size = 0;    // of the whole picture
  uint32_t offset = 0;  // of this piece
  Bytes data;
};

constexpr uint32_t kMaxPicture = 64 * 1024;
constexpr size_t kPictureChunk = 200;

Result<Bytes> encode(const Piece& piece);
Result<Piece> decode_piece(ByteView payload);

// An Ack instead of it means that there is nothing to fetch now.
struct Block {
  Ack ack;
  // Of the data in the firmware. With the manifest, see offer().
  uint32_t offset = 0;
  Bytes data;  // empty if the bridge doesn't have it yet
};

// What a Fetch can ask for: how many chunks, and above that the ways. Older bridges say 0, and
// don't understand a Fetch that asks for several. Devices with 0.21 take all of it as the
// number of chunks, but never ask for more than 5.
constexpr uint32_t offer(uint8_t chunks, uint8_t ways) { return chunks | uint32_t{ways} << 8; }

Bytes encode(const Block& block);
Result<Block> decode_block(ByteView payload);

// domain.name, such as light.turn_on or light.desk. No character in it means
// anything in an MQTT topic or in JSON.
bool valid_id(std::string_view id);

// An entity id, or an entity id, '#' and an attribute name. The attribute can't
// be "state", because its topic is the one of the entity's state.
bool valid_path(std::string_view path);

}  // namespace e2m
