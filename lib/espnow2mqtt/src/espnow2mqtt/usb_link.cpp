#include "espnow2mqtt/usb_link.h"

#include <algorithm>
#include <utility>

namespace e2m {

namespace {

constexpr size_t kCrcSize = 4;
constexpr size_t kMaxContent = 1 + 4 + 4 + kUsbChunk;
constexpr size_t kMaxEncoded = kMaxContent + kCrcSize + 1;
static_assert(kMaxEncoded <= 255);  // so COBS adds one byte

Writer frame(UsbFrameType type) {
  Writer w(kMaxContent);
  w.u8(static_cast<uint8_t>(type));
  return w;
}

Bytes session_frame(UsbFrameType type, uint32_t session) {
  Writer w = frame(type);
  if (type == UsbFrameType::Opened) w.u8(kUsbVersion);
  w.u32(session);
  return *std::move(w).finish();
}

std::optional<Bytes> cobs_decode(ByteView in) {
  Bytes out;
  out.reserve(in.size());
  while (!in.empty()) {
    const size_t next_zero = *in.data();
    if (next_zero == 0 || next_zero > in.size()) return std::nullopt;
    out.insert(out.end(), in.begin() + 1, in.begin() + next_zero);
    in = in.skip(next_zero);
    if (next_zero < 255 && !in.empty()) out.push_back(0);
  }
  return out;
}

}  // namespace

uint32_t crc32(ByteView bytes) {
  // For four bits at a time, of the polynomial that zlib uses
  static constexpr uint32_t kTable[16] = {
      0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4,
      0x4db26158, 0x5005713c, 0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c,
      0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c};
  uint32_t crc = ~0u;
  for (uint8_t byte : bytes) {
    crc ^= byte;
    crc = crc >> 4 ^ kTable[crc & 15];
    crc = crc >> 4 ^ kTable[crc & 15];
  }
  return ~crc;
}

Bytes usb_frame(ByteView content) {
  Writer plain(content.size() + kCrcSize);
  plain.bytes(content);
  plain.u32(crc32(content));

  Bytes out;
  out.reserve(content.size() + kCrcSize + 4);
  out.push_back(0);
  size_t length_at = out.size();  // of the run up to the next zero, which has its length in front
  out.push_back(1);
  for (uint8_t byte : plain.written()) {
    if (out[length_at] == 255) {
      length_at = out.size();
      out.push_back(1);
    }
    if (byte == 0) {
      length_at = out.size();
      out.push_back(1);
    } else {
      out.push_back(byte);
      ++out[length_at];
    }
  }
  out.push_back(0);
  return out;
}

std::optional<Bytes> UsbFrameReader::add(uint8_t byte) {
  if (byte != 0) {
    // Text can go on for ever without a zero
    if (encoded_.size() == kMaxEncoded) too_long_ = true;
    if (!too_long_) encoded_.push_back(byte);
    return std::nullopt;
  }
  const Bytes encoded = std::exchange(encoded_, {});
  if (std::exchange(too_long_, false)) return std::nullopt;
  std::optional<Bytes> content = cobs_decode(encoded);
  if (!content || content->size() <= kCrcSize) return std::nullopt;
  const size_t size = content->size() - kCrcSize;
  Reader crc(ByteView(*content).skip(size));
  content->resize(size);
  if (crc.u32() != crc32(*content)) return std::nullopt;
  return content;
}

// The stream

ByteView UsbStream::on_data(Reader& fields, uint64_t now_ms) {
  const uint32_t position = fields.u32();
  const ByteView bytes = fields.rest();
  if (fields.failed()) return {};
  heard_ = now_ms;
  ack_due_ = true;
  const uint32_t known = wanted_ - position;
  if (known > kUsbWindow) {  // it starts later than wanted_
    gap_ = !told_gap_;
    return {};
  }
  const ByteView fresh = bytes.skip(known);
  if (!fresh.empty()) {
    wanted_ += static_cast<uint32_t>(fresh.size());
    gap_ = told_gap_ = false;
  }
  return fresh;
}

void UsbStream::on_ack(Reader& fields, uint64_t now_ms) {
  const uint32_t position = fields.u32();
  const bool again = fields.u8() != 0;
  if (fields.failed()) return;
  heard_ = now_ms;
  const uint32_t confirmed = position - confirmed_;
  if (confirmed > kUsbWindow || confirmed > out_.size()) return;  // an old one
  if (confirmed > 0) {
    out_.erase(out_.begin(), out_.begin() + confirmed);
    confirmed_ = position;
    on_the_way_ -= std::min<size_t>(on_the_way_, confirmed);  // it can be from before a second try
    progress_at_ = now_ms;
  }
  if (again) on_the_way_ = 0;
}

std::optional<Bytes> UsbStream::next(uint64_t now_ms) {
  if (on_the_way_ > 0 && now_ms - progress_at_ >= kUsbResendMs) on_the_way_ = 0;

  // The answer first, because the other side waits for room
  if (ack_due_ || now_ms - sent_at_ >= kUsbPingMs) {
    Writer w = frame(UsbFrameType::Ack);
    w.u32(session_);
    w.u32(wanted_);
    w.u8(gap_ ? 1 : 0);
    if (gap_) told_gap_ = true;
    ack_due_ = gap_ = false;
    sent_at_ = now_ms;
    return *std::move(w).finish();
  }

  const ByteView chunk = ByteView(out_).first(kUsbWindow).skip(on_the_way_).first(kUsbChunk);
  if (chunk.empty()) return std::nullopt;
  Writer w = frame(UsbFrameType::Data);
  w.u32(session_);
  w.u32(confirmed_ + static_cast<uint32_t>(on_the_way_));
  w.bytes(chunk);
  if (on_the_way_ == 0) progress_at_ = now_ms;
  on_the_way_ += chunk.size();
  sent_at_ = now_ms;
  return *std::move(w).finish();
}

// The bridge's end

// Without it, the computer would notice a restart only with its next frame
UsbLink::UsbLink() : answers_{session_frame(UsbFrameType::Close, 0)} {}

std::vector<UsbLink::Event> UsbLink::receive(ByteView bytes, uint64_t now_ms) {
  std::vector<Event> events;
  for (uint8_t byte : bytes) {
    if (const auto content = reader_.add(byte)) handle(*content, now_ms, events);
  }
  return events;
}

std::vector<UsbLink::Event> UsbLink::tick(uint64_t now_ms) {
  std::vector<Event> events;
  if (stream_ && stream_->is_silent(now_ms)) end(events);
  return events;
}

void UsbLink::send(UsbToComputer type, ByteView body) {
  if (!stream_) return;
  Writer w(body.size() + 5);
  w.u32(static_cast<uint32_t>(body.size() + 1));
  w.u8(static_cast<uint8_t>(type));
  w.bytes(body);
  stream_->write(w.written());
}

void UsbLink::close() {
  if (!stream_) return;
  answers_.push_back(session_frame(UsbFrameType::Close, stream_->session()));
  stream_.reset();
  in_ = {};
}

Bytes UsbLink::next_frame(uint64_t now_ms) {
  if (!answers_.empty()) {
    const Bytes answer = std::move(answers_.front());
    answers_.erase(answers_.begin());
    return usb_frame(answer);
  }
  const std::optional<Bytes> content = stream_ ? stream_->next(now_ms) : std::nullopt;
  return content ? usb_frame(*content) : Bytes();
}

void UsbLink::handle(ByteView content, uint64_t now_ms, std::vector<Event>& out) {
  Reader fields(content);
  const auto type = static_cast<UsbFrameType>(fields.u8());
  if (type == UsbFrameType::Open) {
    open(fields, now_ms, out);
    return;
  }
  const uint32_t session = fields.u32();
  if (fields.failed()) return;
  if (!stream_ || stream_->session() != session) {
    // The bridge has restarted, and the computer doesn't know it yet
    if (type == UsbFrameType::Data || type == UsbFrameType::Ack) {
      const Bytes answer = session_frame(UsbFrameType::Close, session);
      if (std::find(answers_.begin(), answers_.end(), answer) == answers_.end()) answers_.push_back(answer);
    }
    return;
  }
  switch (type) {
    case UsbFrameType::Data: {
      const ByteView fresh = stream_->on_data(fields, now_ms);
      in_.insert(in_.end(), fresh.begin(), fresh.end());
      read_messages(out);
      break;
    }
    case UsbFrameType::Ack:
      stream_->on_ack(fields, now_ms);
      break;
    case UsbFrameType::Close:
      end(out);
      break;
    default:
      break;
  }
}

void UsbLink::open(Reader& fields, uint64_t now_ms, std::vector<Event>& out) {
  const uint8_t version = fields.u8();
  const uint32_t session = fields.u32();
  if (fields.failed() || session == 0) return;
  // Also to another version, so that the computer can tell which one is too old. A repeated
  // question means that the answer got lost.
  answers_ = {session_frame(UsbFrameType::Opened, session)};
  if (version != kUsbVersion || (stream_ && stream_->session() == session)) return;
  end(out);
  stream_.emplace(session, now_ms);
  out.push_back({Event::Kind::Opened});
}

void UsbLink::end(std::vector<Event>& out) {
  if (!stream_) return;
  stream_.reset();
  in_ = {};
  out.push_back({Event::Kind::Closed});
}

void UsbLink::read_messages(std::vector<Event>& out) {
  size_t used = 0;
  while (true) {
    Reader message(ByteView(in_).skip(used));
    const uint32_t size = message.u32();
    if (message.failed()) break;
    if (size == 0 || size > kMaxUsbMessage) {
      answers_.push_back(session_frame(UsbFrameType::Close, stream_->session()));
      end(out);
      return;
    }
    if (in_.size() - used - 4 < size) break;
    const ByteView body = ByteView(in_).skip(used + 5).first(size - 1);
    out.push_back({Event::Kind::Message, {message.u8(), Bytes(body.begin(), body.end())}});
    used += 4 + size;
  }
  in_.erase(in_.begin(), in_.begin() + used);
}

}  // namespace e2m
