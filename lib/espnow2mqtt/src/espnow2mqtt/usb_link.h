#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "espnow2mqtt/bytes.h"

namespace e2m {

// The USB cable between a bridge without Wi-Fi and the computer that has the MQTT
// connection. custom_components/espnow2mqtt/usb_link.py is the other end.
//
// Frames travel between two zero bytes, COBS-encoded, so that nothing else is zero. What
// is not a frame is the bridge's log. A frame has a type, its fields and a CRC-32:
//
//   Open    version u8, session u32             computer to bridge, starts a session
//   Opened  version u8, session u32             the answer
//   Data    session u32, position u32, bytes    a piece of the stream
//   Ack     session u32, position u32, again u8 what the receiver wants next
//   Close   session u32                         the end, or the answer to an unknown session.
//                                               With 0, the bridge has just started.
//
// The bridge says nothing else until a computer has opened a session.
//
// The stream in each direction is a row of messages: size u32, type u8, body. The size
// counts the type and the body.

constexpr uint8_t kUsbVersion = 1;

// What the messages are for. Topics and payloads are as in MQTT, and u16 is a size or a number.

enum class UsbToComputer : uint8_t {
  Info = 1,     // JSON about the bridge, once at the start of a session
  Ready,        // count u8 of the Connected that it answers. What came before was for an earlier connection.
  Publish,      // retain u8, topic size u16, topic, payload
  Subscribe,    // topic
  Unsubscribe,  // topic
  Answer,       // request u16, and why it failed, in words for the user. Empty if it worked.
  Quiet,        // the availability topic belongs to another bridge, so don't say "offline" at the end
  Channels,     // for some channels each: channel u8, networks u8 that reach into it, how busy it is u16
};

enum class UsbToBridge : uint8_t {
  Connected = 1,  // count u8, features u8: the MQTT connection works, and it is a new one
  Disconnected,
  Message,        // topic size u16, topic, payload
  Request,        // request u16, a UsbRequest u8, and what that needs
};

// Features of the computer. An older one sends none.
constexpr uint8_t kUsbTakesFilters = 1;  // subscribes to espnow2mqtt/<mac>/set/+ too

enum class UsbRequest : uint8_t {
  SetBackupKey = 1,  // the key as base64
  SetName,           // the name
  SetLed,            // pin u8, 255 for none, inverted u8
  SetChannel,        // channel u8
  StartUpdate,       // size u32, MD5 as 32 hex digits
  WriteUpdate,       // offset u32, and up to 4 KB of the firmware from there
  FinishUpdate,      // checks the firmware, and restarts the bridge with it
  SetColorLed,       // pin u8, for an LED that takes its color as data
  SetAntenna,        // count u8, that many pins u8 that have to be low, and the rest high
  LeaveUsb,          // the next update is the firmware for Wi-Fi, so keep this one as the way back
  ScanChannels,      // listens on all channels for some seconds, and sends Channels before the answer
};

enum class UsbFrameType : uint8_t { Open = 1, Opened, Data, Ack, Close };

// With it, a frame has no more than 254 bytes to encode, which costs one byte
constexpr size_t kUsbChunk = 240;
// What may be on its way. The receiver needs a buffer for all of it with the frames
// around it, because a serial chip can't make the sender wait.
constexpr uint32_t kUsbWindow = 2048;
constexpr size_t kUsbReceiveBuffer = 3072;

constexpr uint32_t kUsbResendMs = 500;    // the window takes 200 ms at 115200 baud
constexpr uint32_t kUsbPingMs = 2000;     // the longest pause between two frames
constexpr uint32_t kUsbSilenceMs = 10000;  // after it, the other side is gone

// Bigger messages to the bridge end the session
constexpr size_t kMaxUsbMessage = 8192;

struct UsbMessage {
  uint8_t type;
  Bytes body;
};

// The bytes for the cable, with the zeros around them. content is without the CRC.
Bytes usb_frame(ByteView content);

// Finds the frames in what arrives.
class UsbFrameReader {
 public:
  // Takes bytes from the front, up to the end of a frame or all of them. Returns the content of
  // the frame if its CRC is right, so call it until no bytes are left.
  std::optional<Bytes> add(ByteView& bytes);

 private:
  Bytes encoded_;
  bool too_long_ = false;
};

// Both directions of one session, without the start and the end. It is the same on both sides.
class UsbStream {
 public:
  UsbStream(uint32_t session, uint64_t now_ms) : session_(session), heard_(now_ms), sent_at_(now_ms) {}

  uint32_t session() const { return session_; }

  void write(ByteView bytes) { out_.insert(out_.end(), bytes.begin(), bytes.end()); }
  size_t waiting() const { return out_.size(); }  // for a confirmation

  // The fields of a Data or Ack frame for this session. Returns what is new in the stream.
  ByteView on_data(Reader& fields, uint64_t now_ms);
  void on_ack(Reader& fields, uint64_t now_ms);

  // The content of the next frame, if there is something to send.
  std::optional<Bytes> next(uint64_t now_ms);

  bool is_silent(uint64_t now_ms) const { return now_ms - heard_ >= kUsbSilenceMs; }

 private:
  uint32_t session_;
  uint64_t heard_;
  uint64_t sent_at_;  // any frame

  Bytes out_;              // from confirmed_ on
  uint32_t confirmed_ = 0;  // positions run over after 4 GB, so only differences count
  size_t on_the_way_ = 0;   // of out_
  uint64_t progress_at_ = 0;

  uint32_t wanted_ = 0;
  bool ack_due_ = false;
  bool gap_ = false;        // something is missing, and the sender doesn't know it yet
  bool told_gap_ = false;
};

// The bridge's end of the cable, without the port and a clock.
class UsbLink {
 public:
  struct Event {
    enum class Kind : uint8_t { Opened, Closed, Message } kind;
    UsbMessage message{};
  };

  UsbLink();

  std::vector<Event> receive(ByteView bytes, uint64_t now_ms);
  // Call it often. It ends a session when the computer is silent.
  std::vector<Event> tick(uint64_t now_ms);

  bool is_open() const { return stream_.has_value(); }
  // Drops the message if there is no session.
  void send(UsbToComputer type, ByteView body);
  size_t waiting() const { return stream_ ? stream_->waiting() : 0; }
  // Says goodbye. What still waits is lost.
  void close();

  // The next bytes for the cable, empty if there are none now.
  Bytes next_frame(uint64_t now_ms);

 private:
  void handle(ByteView content, uint64_t now_ms, std::vector<Event>& out);
  void open(Reader& fields, uint64_t now_ms, std::vector<Event>& out);
  void end(std::vector<Event>& out);
  void read_messages(std::vector<Event>& out);

  UsbFrameReader reader_;
  std::optional<UsbStream> stream_;
  Bytes in_;                    // the start of a message
  std::vector<Bytes> answers_;  // contents of frames, before the stream
};

}  // namespace e2m
