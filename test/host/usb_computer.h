#pragma once

#include <optional>
#include <utility>

#include "check.h"
#include "espnow2mqtt/usb_link.h"

namespace check {

using e2m::Bytes;
using e2m::ByteView;
using e2m::Reader;
using e2m::UsbFrameReader;
using e2m::UsbFrameType;
using e2m::UsbStream;
using e2m::Writer;

// The computer's end, as far as a test needs it. The real one is in Python.
struct Computer {
  UsbFrameReader reader;
  std::optional<UsbStream> stream;
  Bytes received;  // of the stream
  bool closed = false;

  static Bytes open(uint32_t session, uint8_t version = e2m::kUsbVersion) {
    Writer w(16);
    w.u8(static_cast<uint8_t>(UsbFrameType::Open));
    w.u8(version);
    w.u32(session);
    return e2m::usb_frame(*std::move(w).finish());
  }

  void take(ByteView bytes, uint64_t now) {
    for (uint8_t byte : bytes) {
      const auto content = reader.add(byte);
      if (!content) continue;
      Reader fields(*content);
      const auto type = static_cast<UsbFrameType>(fields.u8());
      if (type == UsbFrameType::Opened) {
        CHECK_EQ(fields.u8(), e2m::kUsbVersion);
        const uint32_t session = fields.u32();
        if (!stream) stream.emplace(session, now);
        continue;
      }
      const uint32_t session = fields.u32();
      if (!stream || (session != stream->session() && session != 0)) continue;
      if (type == UsbFrameType::Close) closed = true;
      if (type == UsbFrameType::Ack) stream->on_ack(fields, now);
      if (type == UsbFrameType::Data) {
        const ByteView fresh = stream->on_data(fields, now);
        received.insert(received.end(), fresh.begin(), fresh.end());
      }
    }
  }
  Bytes next(uint64_t now) {
    const auto content = stream ? stream->next(now) : std::nullopt;
    return content ? e2m::usb_frame(*content) : Bytes();
  }
  void send(uint8_t type, const Bytes& body) { stream->write(as_stream(type, body)); }

  static Bytes as_stream(uint8_t type, const Bytes& body) {
    Writer w(body.size() + 5);
    w.u32(static_cast<uint32_t>(body.size() + 1));
    w.u8(type);
    w.bytes(body);
    return *std::move(w).finish();
  }
};

}  // namespace check
