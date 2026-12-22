#include "espnow2mqtt/bridge.h"

#include <utility>

#include "espnow2mqtt/report.h"

namespace e2m {
namespace {

constexpr uint8_t kAckTtl = 2;

}  // namespace

void Bridge::add_device(const Mac& mac, const Key& key, const SavedDevice& saved) {
  Device device;
  device.key = key;
  if (saved.last_seq) device.replay = ReplayGuard(*saved.last_seq);
  Result<Description> description = decode_description(saved.description);
  if (description) {
    device.stored = StoredDescription{saved.description, description_hash(saved.description),
                                      std::move(*description)};
  }
  devices_.insert_or_assign(mac, std::move(device));
}

Result<Received> Bridge::receive(ByteView frame) {
  Result<Header> peeked = peek_header(frame);
  if (!peeked) return peeked.error();
  if (packet_info(peeked->type).direction != Direction::DeviceToBridge) {
    return Error::WrongDirection;
  }
  auto found = devices_.find(peeked->origin);
  if (found == devices_.end()) return Error::UnknownDevice;
  if (peeked->type != PacketType::Describe && peeked->type != PacketType::Report) {
    return Error::Unsupported;
  }

  Device& device = found->second;
  Result<Packet> packet = open(device.key, frame);
  if (!packet) return packet.error();
  const Header& header = packet->header;

  // The device resends its last frame when the Ack was lost.
  if (device.replay.last() == header.seq) {
    if (device.refused) return *device.refused;
    return acknowledge(device, header, Received{});
  }
  if (!device.replay.accept(header.seq)) return Error::Replayed;

  Result<Received> received = header.type == PacketType::Describe ? describe(device, *packet)
                                                                  : report(device, *packet);
  device.refused.reset();
  if (!received) {
    device.refused = received.error();
    return received;
  }
  return acknowledge(device, header, std::move(*received));
}

Result<Received> Bridge::describe(Device& device, const Packet& packet) const {
  Result<std::optional<Bytes>> assembled =
      device.assembler.add(packet.header.desc_hash, packet.payload);
  if (!assembled) return assembled.error();
  if (!*assembled) return Received{};
  Bytes& encoded = **assembled;
  Result<Description> description = decode_description(encoded);
  if (!description) return description.error();

  Received received;
  received.discovery =
      device_discovery(packet.header.origin, own_, *description,
                       device.stored ? &device.stored->description : nullptr);
  if (!device.stored || device.stored->encoded != encoded) {
    received.description_changed = true;
    device.stored = StoredDescription{std::move(encoded), packet.header.desc_hash,
                                      std::move(*description)};
  }
  return received;
}

Result<Received> Bridge::report(const Device& device, const Packet& packet) {
  if (unusable(device, packet.header)) return Received{};
  Result<Report> report = decode_report(packet.payload);
  if (!report) return report.error();
  Result<std::vector<Message>> messages =
      report_messages(packet.header.origin, device.stored->description, *report);
  if (!messages) return messages.error();
  Received received;
  received.messages = std::move(*messages);
  return received;
}

bool Bridge::unusable(const Device& device, const Header& header) {
  return header.type == PacketType::Report &&
         (!device.stored || device.stored->hash != header.desc_hash);
}

Result<Received> Bridge::acknowledge(const Device& device, const Header& header,
                                     Received received) {
  Result<Seq> seq = seq_.next();
  if (!seq) return seq.error();
  Ack ack;
  ack.in_reply_to = header.seq.counter;
  ack.describe_again = unusable(device, header);
  const uint16_t desc_hash = device.stored ? device.stored->hash : 0;
  Result<Bytes> reply =
      seal(device.key, Header{PacketType::Ack, own_, *seq, desc_hash, kAckTtl}, encode(ack));
  if (!reply) return reply.error();
  received.device = header.origin;
  received.reply = std::move(*reply);
  return received;
}

std::vector<Message> Bridge::discovery() const {
  std::vector<Message> messages = {bridge_discovery(own_)};
  for (const auto& [mac, device] : devices_) {
    if (!device.stored) continue;
    for (Message& message : device_discovery(mac, own_, device.stored->description)) {
      messages.push_back(std::move(message));
    }
  }
  return messages;
}

std::optional<SavedDevice> Bridge::saved(const Mac& mac) const {
  auto found = devices_.find(mac);
  if (found == devices_.end()) return std::nullopt;
  const Device& device = found->second;
  return SavedDevice{device.replay.last(), device.stored ? device.stored->encoded : Bytes()};
}

}  // namespace e2m
