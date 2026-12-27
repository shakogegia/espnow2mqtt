#pragma once

// Drives a Bridge with frames that a device could have sent.

#include <algorithm>
#include <string>
#include <vector>

#include "check.h"
#include "espnow2mqtt/bridge.h"

namespace rig {

using namespace e2m;

inline const Mac kBridge = {0x34, 0x85, 0x18, 0x0d, 0x0e, 0x0f};
inline constexpr uint32_t kBridgeEpoch = 5;

inline Entity make_entity(uint8_t id, EntityKind kind, std::string key, std::string name) {
  Entity e;
  e.id = id;
  e.kind = kind;
  e.key = std::move(key);
  e.name = std::move(name);
  return e;
}

inline Description hall_node() {
  Description d;
  d.name = "Hall node";
  d.model = "HN-1";
  d.sw_version = "1.2.0";
  Entity button = make_entity(2, EntityKind::Event, "button", "Button");
  button.options = {"single", "double"};
  d.entities = {make_entity(1, EntityKind::Sensor, "temperature", "Temperature"), button};
  return d;
}

// A clock reading, and when the bridges booted: long enough before it that they answer,
// and so late that kBridgeEpoch is still a recent one.
inline constexpr uint64_t kNow = 1000000;
inline constexpr uint64_t kBooted = kNow - 5500;
inline constexpr RadioInfo kClose = {{0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc3}, -50};

// Seals frames the way a device does.
struct Device {
  Mac mac;
  Key key;
  uint32_t epoch = 1;
  uint32_t counter = 0;
  uint32_t peer_epoch = kBridgeEpoch;
  Bytes description = {};

  uint16_t hash() const { return description_hash(description); }

  Bytes frame(PacketType type, ByteView payload) {
    Result<Bytes> sealed =
        seal(key, Header{type, mac, Seq{epoch, counter++}, peer_epoch, hash(), 2}, payload);
    return sealed ? *sealed : Bytes();
  }

  template <class Payload>
  Bytes frame(PacketType type, const Payload& payload) {
    Result<Bytes> encoded = encode(payload);
    return encoded ? frame(type, ByteView(*encoded)) : Bytes();
  }

  Bytes report(const Report& report) { return frame(PacketType::Report, report); }
  Bytes hello(const Hello& hello = {}) { return frame(PacketType::Hello, hello); }

  std::vector<Bytes> describe() {
    std::vector<Bytes> frames;
    Result<std::vector<Bytes>> parts = split_description(description);
    if (!parts) return frames;
    for (const Bytes& part : *parts) frames.push_back(frame(PacketType::Describe, ByteView(part)));
    return frames;
  }

  void set(const Description& d) {
    Result<Bytes> encoded = encode(d);
    description = encoded ? *encoded : Bytes();
  }
};

inline Device hall_device() {
  Device d{{0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc3}, {{1, 2, 3, 4, 5, 6, 7, 8, 9}}};
  d.set(hall_node());
  return d;
}

inline Device other_device() {
  Device d{{0x24, 0x6f, 0x28, 0xff, 0xff, 0xff}, {{9, 8, 7}}};
  d.set(hall_node());
  return d;
}

inline const std::string kBridgeStateTopic = "espnow2mqtt/bridge/state";
inline const std::string kClaimTopic = "espnow2mqtt/bridge/claim";

// Connects a bridge that nobody contests the name of.
inline Effects start(Bridge& bridge, uint64_t now) {
  Effects asked = bridge.on_mqtt_connected(now);
  Effects out = bridge.on_mqtt_message(bridge.id().topic(kClaimPart),
                                       claim_text({bridge.id().mac}), now);
  out.subscribe.insert(out.subscribe.begin(), asked.subscribe.begin(), asked.subscribe.end());
  return out;
}

// Runs tick() until the bridge has its name and every device is announced.
inline Effects connect(Bridge& bridge, uint64_t now = kNow) {
  Effects all = start(bridge, now - 5000);
  auto keep = [&](const Effects& more) {
    all.publish.insert(all.publish.end(), more.publish.begin(), more.publish.end());
    all.subscribe.insert(all.subscribe.end(), more.subscribe.begin(), more.subscribe.end());
  };
  for (size_t i = 0; i <= kMaxDevices; ++i) keep(bridge.tick(now));
  return all;
}

// The broker says that this device belongs to the bridge, as it does after the
// first packet of each device.
inline void own(Bridge& bridge, const Device& device) {
  bridge.on_mqtt_message(owner_topic(device.mac),
                         owner_text({bridge.id().mac, 1, key_mark(device.key)}), kNow);
}

inline Bridge bridge_with(const std::vector<Device>& devices, uint32_t epoch = kBridgeEpoch) {
  Bridge bridge(kBridge, epoch, kBooted);
  for (const Device& device : devices) bridge.restore({device.mac, {device.key, {}}});
  connect(bridge);
  for (const Device& device : devices) own(bridge, device);
  return bridge;
}

inline Effects receive(Bridge& bridge, const Bytes& frame, uint64_t now = kNow) {
  return bridge.receive(frame, kClose, now);
}

// Sends every part of the description. Returns the effects of the last one.
inline Effects describe(Bridge& bridge, Device& device, uint64_t now = kNow) {
  Effects last;
  for (const Bytes& frame : device.describe()) last = receive(bridge, frame, now);
  return last;
}

// A bridge that knows the device's description and just published its
// diagnostics, so that they don't show up in the next messages.
inline Bridge ready_bridge(Device& device) {
  Bridge bridge = bridge_with({device});
  describe(bridge, device);
  receive(bridge, device.report(Report{}));
  return bridge;
}

struct Answer {
  Header header;
  Bytes payload;

  Ack ack() const {
    Reader r(payload);
    Result<Ack> ack = decode_ack(ByteView(payload).first(5));
    return ack ? *ack : Ack{};
  }
};

// Opens the only frame that the bridge sent, the way the device does.
inline Result<Answer> opened(const Device& device, const Effects& effects) {
  if (effects.refused && *effects.refused != Error::OtherEpoch) return *effects.refused;
  if (effects.send.size() != 1) return Error::Truncated;
  Result<Packet> packet = open(device.key, effects.send[0].bytes);
  if (!packet) return packet.error();
  return Answer{packet->header, packet->payload};
}

// Sends what seal_it makes. If the bridge asks for it with its new epoch, sends it again,
// as a device does. Returns the effects of both together.
template <class SealIt>
Effects exchange(Bridge& bridge, Device& device, SealIt seal_it, uint64_t now = kNow) {
  Effects first = receive(bridge, seal_it(), now);
  if (first.refused != Error::OtherEpoch) return first;
  Result<Answer> answer = opened(device, first);
  CHECK(answer.ok() && answer->ack().resync);
  if (!answer) return first;
  device.peer_epoch = answer->header.seq.epoch;
  Effects second = receive(bridge, seal_it(), now);
  if (!second.epoch) second.epoch = first.epoch;
  second.publish.insert(second.publish.begin(), first.publish.begin(), first.publish.end());
  return second;
}

inline std::vector<std::string> topics(const Effects& effects) {
  std::vector<std::string> out;
  for (const Publish& p : effects.publish) out.push_back(p.topic);
  return out;
}

inline std::string payload_on(const Effects& effects, const std::string& topic) {
  std::string found = "(nothing)";
  for (const Publish& p : effects.publish) {
    if (p.topic == topic) found = p.payload;
  }
  return found;
}

inline const std::string kHallTopic = "homeassistant/device/espnow2mqtt_246f28a1b2c3/config";
inline const std::string kState = "espnow2mqtt/246f28a1b2c3/state/temperature";
inline const std::string kEvent = "espnow2mqtt/246f28a1b2c3/event/button";
inline const std::string kDiagnostics = "espnow2mqtt/246f28a1b2c3/diagnostics";

// The device's side of a pairing, by hand.
struct Joiner {
  Device device = hall_device();
  KeyPair keys = *generate_key_pair();
  std::string code = "";
  CodeSupport support = CodeSupport::Unknown;

  Bytes request() {
    const Header header{PacketType::PairReq, device.mac, Seq{device.epoch, device.counter++},
                        static_cast<uint32_t>(support), 0, 2};
    Result<Bytes> frame = frame_plain(header, keys.public_key);
    return frame ? *frame : Bytes();
  }

  // Takes over the key if the answer proves the secret and the code.
  Result<void> accept(const Effects& effects) {
    if (effects.refused) return *effects.refused;
    if (effects.send.size() != 1) return Error::Truncated;
    Result<Packet> packet = open_plain(effects.send[0].bytes);
    if (!packet) return packet.error();
    Result<PairResp> response = decode_pair_resp(packet->payload);
    if (!response) return response.error();
    if (response->device != keys.public_key) return Error::BadValue;
    Result<SharedSecret> shared = shared_secret(keys.private_key, response->bridge);
    if (!shared) return shared.error();
    Result<PairingResult> result =
        derive_pairing(*shared, {keys.public_key, response->bridge, device.mac,
                                 packet->header.origin, code});
    if (!result) return result.error();
    if (!same_confirm(result->confirm, response->confirm)) return Error::AuthFailed;
    device.key = result->key;
    return {};
  }
};

// The same with a CodePairReq.
struct CodeJoiner {
  Device device = hall_device();
  std::string code;
  SessionId session = {5};
  KeyPair keys = *code_key_pair(code, session, device.mac);

  explicit CodeJoiner(std::string its_code) : code(std::move(its_code)) {}

  Bytes request() {
    const Header header{PacketType::CodePairReq, device.mac, Seq{device.epoch, device.counter++}, 0,
                        0, 2};
    return *frame_plain(header, encode(CodePairReq{session, keys.public_key}));
  }

  Result<void> accept(const Effects& effects) {
    if (effects.refused) return *effects.refused;
    if (effects.send.size() != 1) return Error::Truncated;
    Result<Packet> packet = open_plain(effects.send[0].bytes);
    if (!packet) return packet.error();
    if (packet->header.type != PacketType::CodePairResp) return Error::UnknownType;
    Result<CodePairResp> response = decode_code_pair_resp(packet->payload);
    if (!response) return response.error();
    if (response->device != keys.public_key) return Error::BadValue;
    Result<CodePairingResult> result = derive_code_pairing(
        *shared_secret(keys.private_key, response->bridge), CodePairReq{session, keys.public_key},
        response->bridge, packet->header.origin);
    if (!result) return result.error();
    if (!same_confirm(result->confirm, response->confirm)) return Error::AuthFailed;
    device.key = result->key;
    return {};
  }
};

}  // namespace rig
