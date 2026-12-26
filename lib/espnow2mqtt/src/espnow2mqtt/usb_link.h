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
//   Close   session u32                         the end, or the answer to an unknown session
//
// The stream in each direction is a row of messages: size u32, type u8, body. The size
// counts the type and the body.

constexpr uint8_t kUsbVersion = 1;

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

uint32_t crc32(ByteView bytes);

// The bytes for the cable, with the zeros around them. content is without the CRC.
Bytes usb_frame(ByteView content);

// Finds the frames in what arrives.
class UsbFrameReader {
 public:
  // Returns the content of a frame when its last byte came and its CRC is right.
  std::optional<Bytes> add(uint8_t byte);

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

  std::vector<Event> receive(ByteView bytes, uint64_t now_ms);
  // Call it often. It ends a session when the computer is silent.
  std::vector<Event> tick(uint64_t now_ms);

  bool is_open() const { return stream_.has_value(); }
  // Drops the message if there is no session.
  void send(uint8_t type, ByteView body);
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
