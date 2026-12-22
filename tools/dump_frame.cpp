// Prints sealed frames and their inputs, one per line, for check_frame.py.

#include <cstdio>
#include <string>

#include "espnow2mqtt/protocol.h"

using namespace e2m;

namespace {

std::string hex(ByteView bytes) {
  std::string out;
  char buf[3];
  for (uint8_t b : bytes) {
    std::snprintf(buf, sizeof buf, "%02x", b);
    out += buf;
  }
  return out;
}

int dump(const Key& key, const Header& header, ByteView payload) {
  Result<Bytes> frame = seal(key, header, payload);
  if (!frame) {
    std::fprintf(stderr, "seal failed: %s\n", error_name(frame.error()));
    return 1;
  }
  std::printf("type=%u key=%s origin=%s epoch=%lu counter=%lu peer_epoch=%lu desc_hash=%u ttl=%u payload=%s frame=%s\n",
              static_cast<unsigned>(header.type), hex(key.bytes).c_str(),
              hex(header.origin).c_str(), static_cast<unsigned long>(header.seq.epoch),
              static_cast<unsigned long>(header.seq.counter),
              static_cast<unsigned long>(header.peer_epoch), header.desc_hash, header.ttl,
              hex(payload).c_str(), hex(*frame).c_str());
  return 0;
}

}  // namespace

int main() {
  const Key key = {{0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6, 0xab, 0xf7, 0x15, 0x88, 0x09,
                    0xcf, 0x4f, 0x3c}};
  const Mac device = {0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc3};
  const Mac bridge = {0x34, 0x85, 0x18, 0x0d, 0x0e, 0x0f};
  const Bytes report = {0x02, 0x01, 0x03, 0x00, 0x00, 0xac, 0x41, 0x02, 0x01, 0x01};
  const Bytes ack = {0x2a, 0x00, 0x00, 0x00, 0x03};
  return dump(key, Header{PacketType::Report, device, Seq{3, 41}, 7, 0x5a17, 2}, report) |
         dump(key, Header{PacketType::Ack, bridge, Seq{0x01000000, 0xfffffffe}, 3, 0x5a17, 0}, ack);
}
