#include <deque>
#include <random>
#include <string>

#include "check.h"
#include "espnow2mqtt/usb_link.h"

using namespace e2m;

namespace {

using Kind = UsbLink::Event::Kind;

// The computer's end, as far as a test needs it. The real one is in Python.
struct Computer {
  UsbFrameReader reader;
  std::optional<UsbStream> stream;
  Bytes received;
  bool closed = false;

  static Bytes open(uint32_t session, uint8_t version = kUsbVersion) {
    Writer w(16);
    w.u8(static_cast<uint8_t>(UsbFrameType::Open));
    w.u8(version);
    w.u32(session);
    return usb_frame(*std::move(w).finish());
  }

  void take(ByteView bytes, uint64_t now) {
    for (uint8_t byte : bytes) {
      const auto content = reader.add(byte);
      if (!content) continue;
      Reader fields(*content);
      const auto type = static_cast<UsbFrameType>(fields.u8());
      if (type == UsbFrameType::Opened) {
        CHECK_EQ(fields.u8(), kUsbVersion);
        const uint32_t session = fields.u32();
        if (!stream) stream.emplace(session, now);
        continue;
      }
      if (!stream || fields.u32() != stream->session()) continue;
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
    return content ? usb_frame(*content) : Bytes();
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

Bytes noise(std::mt19937& random, size_t size) {
  Bytes out(size);
  // Many zeros, and long runs without one
  const uint32_t range = random() % 2 ? 4 : 256;
  for (uint8_t& byte : out) byte = static_cast<uint8_t>(random() % range + (range == 256 ? 0 : random() % 2));
  return out;
}

std::optional<Bytes> read(ByteView bytes) {
  UsbFrameReader reader;
  std::optional<Bytes> found;
  for (uint8_t byte : bytes) {
    if (auto content = reader.add(byte)) {
      CHECK(!found);
      found = content;
    }
  }
  return found;
}

struct Pair {
  UsbLink bridge;
  Computer computer;
  uint64_t now = 1000;

  Pair() {
    CHECK_EQ(bridge.receive(Computer::open(7), now).size(), 1u);
    computer.take(bridge.next_frame(now), now);
    CHECK(computer.stream.has_value());
  }
};

}  // namespace

TEST(usb_crc_is_the_one_of_zlib) {
  CHECK_EQ(crc32(check::text("123456789")), 0xCBF43926u);
  CHECK_EQ(crc32({}), 0u);
}

// custom_components/espnow2mqtt/usb_link.py has the same examples
TEST(usb_frames_look_like_this) {
  CHECK_EQ(Computer::open(0x01020304), check::hex("00 0b 01 01 04 03 02 01 ac 20 eb 8f 00"));
  CHECK_EQ(usb_frame(check::hex("03 00 00 41")), check::hex("00 02 03 01 06 41 f4 01 2a 32 00"));
}

TEST(usb_frames_carry_any_bytes) {
  std::mt19937 random(1);
  for (size_t size = 1; size <= 9 + kUsbChunk; ++size) {
    for (const Bytes& content : {noise(random, size), Bytes(size, 0), Bytes(size, 0xFF)}) {
      const Bytes encoded = usb_frame(content);
      CHECK(encoded.size() <= size + 4 + 3);
      CHECK_EQ(std::count(encoded.begin(), encoded.end(), 0), 2);
      const auto decoded = read(encoded);
      CHECK(decoded.has_value() && *decoded == content);
    }
  }
}

TEST(usb_reader_drops_what_is_damaged_and_finds_the_next_frame) {
  const Bytes good = usb_frame(check::text("a frame"));
  for (size_t at = 0; at < good.size(); ++at) {
    for (int bit = 0; bit < 8; ++bit) {
      Bytes bytes = good;
      bytes[at] ^= static_cast<uint8_t>(1 << bit);
      // The first zero may be damaged, because nothing was in front of it
      if (at > 0) CHECK(!read(bytes));
      bytes.insert(bytes.end(), good.begin(), good.end());
      UsbFrameReader reader;
      size_t frames = 0;
      for (uint8_t byte : bytes) frames += reader.add(byte).has_value();
      CHECK(frames >= 1);
    }
  }
}

TEST(usb_reader_ignores_the_log) {
  Bytes bytes = check::text("[I][app:001]: " + std::string(1000, 'x') + "\r\n");
  const Bytes frame = usb_frame(check::text("a frame"));
  bytes.insert(bytes.end(), frame.begin(), frame.end());
  CHECK(read(bytes) == check::text("a frame"));
}

TEST(usb_bridge_is_silent_until_somebody_opens_a_session) {
  UsbLink bridge;
  bridge.send(1, check::text("lost"));
  CHECK(!bridge.is_open());
  CHECK_EQ(bridge.waiting(), 0u);
  for (uint64_t now = 0; now < 60000; now += 100) {
    CHECK(bridge.tick(now).empty());
    CHECK(bridge.next_frame(now).empty());
  }
}

TEST(usb_messages_go_both_ways) {
  Pair pair;
  const Bytes big(5000, 0xAB);
  pair.bridge.send(3, big);
  pair.bridge.send(4, {});
  pair.computer.send(9, big);
  std::vector<UsbLink::Event> events;
  for (int i = 0; i < 100; ++i) {
    pair.now += 5;
    for (auto& event : pair.bridge.receive(pair.computer.next(pair.now), pair.now)) events.push_back(event);
    pair.computer.take(pair.bridge.next_frame(pair.now), pair.now);
  }
  Bytes expected = Computer::as_stream(3, big);
  const Bytes second = Computer::as_stream(4, {});
  expected.insert(expected.end(), second.begin(), second.end());
  CHECK_EQ(pair.computer.received, expected);
  CHECK_EQ(pair.bridge.waiting(), 0u);
  REQUIRE(events.size() == 1);
  CHECK(events[0].kind == Kind::Message);
  CHECK_EQ(events[0].message.type, 9);
  CHECK_EQ(events[0].message.body, big);
}

TEST(usb_never_sends_more_than_the_window_without_an_answer) {
  Pair pair;
  pair.bridge.send(1, Bytes(10000, 1));
  size_t bytes = 0;
  for (int i = 0; i < 100; ++i) bytes += pair.bridge.next_frame(pair.now).size();
  CHECK(bytes > kUsbWindow);
  CHECK(bytes < kUsbReceiveBuffer);
}

TEST(usb_sends_again_what_got_no_answer) {
  Pair pair;
  pair.bridge.send(1, check::text("again"));
  const Bytes first = pair.bridge.next_frame(pair.now);
  CHECK(!first.empty());
  CHECK(pair.bridge.next_frame(pair.now + kUsbResendMs - 1).empty());
  CHECK_EQ(pair.bridge.next_frame(pair.now + kUsbResendMs), first);
}

TEST(usb_asks_at_once_for_what_is_missing) {
  Pair pair;
  pair.bridge.send(1, Bytes(1000, 1));
  std::vector<Bytes> frames;
  while (true) {
    frames.push_back(pair.bridge.next_frame(pair.now));
    if (frames.back().empty()) break;
  }
  pair.computer.take(frames[1], pair.now);
  pair.bridge.receive(pair.computer.next(pair.now), pair.now);
  CHECK_EQ(pair.bridge.next_frame(pair.now), frames[0]);
  // Once is enough, because the rest of the first try still arrives
  pair.computer.take(frames[2], pair.now);
  pair.bridge.receive(pair.computer.next(pair.now), pair.now);
  CHECK_EQ(pair.bridge.next_frame(pair.now), frames[1]);
}

TEST(usb_session_ends_after_silence_but_not_while_both_are_there) {
  Pair pair;
  for (const uint64_t end = pair.now + 60000; pair.now < end; pair.now += 50) {
    CHECK(pair.bridge.receive(pair.computer.next(pair.now), pair.now).empty());
    CHECK(pair.bridge.tick(pair.now).empty());
    pair.computer.take(pair.bridge.next_frame(pair.now), pair.now);
    CHECK(!pair.computer.stream->is_silent(pair.now));
  }
  pair.now += kUsbSilenceMs;
  const auto events = pair.bridge.tick(pair.now);
  REQUIRE(events.size() == 1);
  CHECK(events[0].kind == Kind::Closed);
  CHECK(!pair.bridge.is_open());
}

TEST(usb_a_new_session_replaces_the_old_one) {
  Pair pair;
  pair.bridge.send(1, Bytes(1000, 1));
  // The same question again is a lost answer
  CHECK(pair.bridge.receive(Computer::open(7), pair.now).empty());
  CHECK(!pair.bridge.next_frame(pair.now).empty());
  CHECK(pair.bridge.waiting() > 1000);

  const auto events = pair.bridge.receive(Computer::open(8), pair.now);
  REQUIRE(events.size() == 2);
  CHECK(events[0].kind == Kind::Closed);
  CHECK(events[1].kind == Kind::Opened);
  CHECK_EQ(pair.bridge.waiting(), 0u);
}

TEST(usb_tells_a_computer_that_the_bridge_has_restarted) {
  Pair pair;
  pair.bridge = UsbLink();
  pair.computer.send(1, check::text("to the old one"));
  CHECK(pair.bridge.receive(pair.computer.next(pair.now), pair.now).empty());
  CHECK(!pair.bridge.is_open());
  pair.computer.take(pair.bridge.next_frame(pair.now), pair.now);
  CHECK(pair.computer.closed);
  CHECK(pair.bridge.next_frame(pair.now).empty());
}

TEST(usb_says_goodbye) {
  Pair pair;
  pair.bridge.close();
  CHECK(!pair.bridge.is_open());
  pair.computer.take(pair.bridge.next_frame(pair.now), pair.now);
  CHECK(pair.computer.closed);
}

TEST(usb_answers_another_version_without_a_session) {
  UsbLink bridge;
  CHECK(bridge.receive(Computer::open(7, kUsbVersion + 1), 0).empty());
  CHECK(!bridge.is_open());
  const auto answer = read(bridge.next_frame(0));
  REQUIRE(answer.has_value());
  CHECK_EQ(*answer, check::hex("02 01 07 00 00 00"));
}

TEST(usb_a_message_with_an_impossible_size_ends_the_session) {
  for (const char* size : {"00 00 00 00", "01 20 00 00", "ff ff ff ff"}) {
    Pair pair;
    pair.computer.stream->write(check::hex(size));
    const auto events = pair.bridge.receive(pair.computer.next(pair.now), pair.now);
    REQUIRE(events.size() == 1);
    CHECK(events[0].kind == Kind::Closed);
    pair.computer.take(pair.bridge.next_frame(pair.now), pair.now);
    CHECK(pair.computer.closed);
  }
}

// A cable that loses, changes and adds bytes. Everything arrives once and in order, or the
// session ends.
TEST(usb_stream_survives_a_bad_cable) {
  for (uint32_t seed = 1; seed <= 60; ++seed) {
    std::mt19937 random(seed);
    Pair pair;
    const uint32_t damage = seed % 4 == 0 ? 0 : 40 + random() % 400;  // one byte in so many hundreds
    const auto cable = [&](const Bytes& bytes) {
      Bytes out;
      for (uint8_t byte : bytes) {
        switch (damage ? random() % (damage * 100) : 9) {
          case 0: break;
          case 1: out.push_back(static_cast<uint8_t>(byte ^ 1 << random() % 8)); break;
          case 2: out.insert(out.end(), {byte, static_cast<uint8_t>(random())}); break;
          default: out.push_back(byte);
        }
      }
      return out;
    };
    Bytes sent;
    std::vector<Bytes> to_bridge;
    size_t arrived = 0;
    for (int i = 0; i < 40; ++i) {
      const Bytes down = noise(random, random() % 3000), up = noise(random, random() % 3000);
      pair.bridge.send(static_cast<uint8_t>(i), down);
      const Bytes stream = Computer::as_stream(static_cast<uint8_t>(i), down);
      sent.insert(sent.end(), stream.begin(), stream.end());
      pair.computer.send(static_cast<uint8_t>(i), up);
      to_bridge.push_back(up);
    }
    for (int i = 0; i < 100000 && (pair.bridge.waiting() || pair.computer.stream->waiting()); ++i) {
      pair.now += random() % 30;
      if (random() % 3 == 0) {
        for (const auto& event : pair.bridge.receive(cable(pair.computer.next(pair.now)), pair.now)) {
          REQUIRE(event.kind == Kind::Message);
          CHECK_EQ(event.message.type, arrived);
          CHECK_EQ(event.message.body, to_bridge[arrived++]);
        }
      } else {
        pair.computer.take(cable(pair.bridge.next_frame(pair.now)), pair.now);
      }
    }
    CHECK_EQ(arrived, to_bridge.size());
    CHECK_EQ(pair.computer.received, sent);
  }
}

TEST(usb_bridge_takes_any_garbage) {
  std::mt19937 random(5);
  UsbLink bridge;
  for (uint64_t now = 0; now < 20000; ++now) {
    Bytes content = noise(random, 1 + random() % 40);
    content[0] = static_cast<uint8_t>(random() % 7);
    // Mostly for a session that exists
    if (content.size() > 6 && random() % 8) std::fill(content.begin() + 1, content.begin() + 6, 1);
    bridge.receive(random() % 4 ? usb_frame(content) : content, now);
    bridge.next_frame(now);
    bridge.tick(now);
    if (random() % 10 == 0) bridge.send(1, noise(random, random() % 500));
  }
}
