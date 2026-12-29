// Prints sealed frames and pairing derivations with their inputs, one per
// line, for check_vectors.py.

#include <cstdio>
#include <cstring>
#include <string>

#include "espnow2mqtt/base64.h"
#include "espnow2mqtt/pairing.h"
#include "espnow2mqtt/protocol.h"
#include "espnow2mqtt/sealed.h"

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

int dump_frame(const Key& key, const Header& header, ByteView payload) {
  Result<Bytes> frame = seal(key, header, payload);
  if (!frame) {
    std::fprintf(stderr, "seal failed: %s\n", error_name(frame.error()));
    return 1;
  }
  std::printf("frame type=%u key=%s origin=%s epoch=%lu counter=%lu peer_epoch=%lu desc_hash=%u ttl=%u payload=%s sealed=%s\n",
              static_cast<unsigned>(header.type), hex(key.bytes).c_str(),
              hex(header.origin).c_str(), static_cast<unsigned long>(header.seq.epoch),
              static_cast<unsigned long>(header.seq.counter),
              static_cast<unsigned long>(header.peer_epoch), header.desc_hash, header.ttl,
              hex(payload).c_str(), hex(*frame).c_str());
  return 0;
}

// The device's side of a pairing. The bridge's side must give the same result.
int dump_pairing(const PrivateKey& device_private, const PrivateKey& bridge_private,
                 const Mac& device, const Mac& bridge, const char* code) {
  Result<PublicKey> device_public = public_key_of(device_private);
  Result<PublicKey> bridge_public = public_key_of(bridge_private);
  if (!device_public || !bridge_public) return 1;
  Result<SharedSecret> shared = shared_secret(device_private, *bridge_public);
  if (!shared) return 1;
  const PairingTranscript transcript{*device_public, *bridge_public, device, bridge, code};
  Result<PairingResult> result = derive_pairing(*shared, transcript);
  if (!result) return 1;
  std::printf("pairing device_private=%s bridge_private=%s device=%s bridge=%s code=%s "
              "response=%s key=%s\n",
              hex(device_private).c_str(), hex(bridge_private).c_str(), hex(device).c_str(),
              hex(bridge).c_str(),
              hex(ByteView(reinterpret_cast<const uint8_t*>(code), std::strlen(code))).c_str(),
              hex(encode(PairResp{*device_public, *bridge_public, result->confirm})).c_str(),
              hex(result->key.bytes).c_str());
  return 0;
}

// Both sides of a pairing with a code. The keys are new in each run.
int dump_code_pairing(const SessionId& session, const Mac& device, const Mac& bridge,
                      const std::string& code) {
  Result<KeyPair> of_device = code_key_pair(code, session, device);
  Result<KeyPair> of_bridge = code_key_pair(code, session, device);
  if (!of_device || !of_bridge) return 1;
  Result<SharedSecret> shared = shared_secret(of_device->private_key, of_bridge->public_key);
  if (!shared) return 1;
  const CodePairReq request{session, of_device->public_key};
  Result<CodePairingResult> result =
      derive_code_pairing(*shared, request, of_bridge->public_key, bridge);
  if (!result) return 1;
  std::printf("code_pairing device_private=%s bridge_private=%s session=%s device=%s bridge=%s "
              "code=%s request=%s response=%s key=%s\n",
              hex(of_device->private_key).c_str(), hex(of_bridge->private_key).c_str(),
              hex(session).c_str(), hex(device).c_str(), hex(bridge).c_str(),
              hex(Bytes(code.begin(), code.end())).c_str(), hex(encode(request)).c_str(),
              hex(encode(CodePairResp{request.device, of_bridge->public_key, result->confirm})).c_str(),
              hex(result->key.bytes).c_str());
  return 0;
}

// A secret as its sender seals it. The bridge has the receiver's key. The sender's key is new in
// each run.
int dump_sealed(const PrivateKey& receiver_private, std::string_view purpose, ByteView secret) {
  Result<PublicKey> receiver = public_key_of(receiver_private);
  if (!receiver) return 1;
  Result<std::string> sealed = seal_secret(*receiver, purpose, secret);
  if (!sealed) return 1;
  Result<Bytes> bytes = from_base64(*sealed);
  if (!bytes) return 1;
  std::printf("sealed receiver_private=%s purpose=%s travels=%s secret=%s\n",
              hex(receiver_private).c_str(), hex(Bytes(purpose.begin(), purpose.end())).c_str(),
              hex(*bytes).c_str(), hex(secret).c_str());
  return 0;
}

}  // namespace

int main() {
  const Key key = {{0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6, 0xab, 0xf7, 0x15, 0x88, 0x09,
                    0xcf, 0x4f, 0x3c}};
  const Mac device = {0x24, 0x6f, 0x28, 0xa1, 0xb2, 0xc3};
  const Mac bridge = {0x34, 0x85, 0x18, 0x0d, 0x0e, 0x0f};
  PrivateKey device_private;
  PrivateKey bridge_private;
  for (uint8_t i = 0; i < 32; ++i) {
    device_private[i] = 3 * i + 1;
    bridge_private[i] = 0xf0 - i;
  }
  const Bytes report = {0x02, 0x01, 0x03, 0x00, 0x00, 0xac, 0x41, 0x02, 0x01, 0x01};
  const Bytes ack = {0x2a, 0x00, 0x00, 0x00, 0x03};
  int failed = 0;
  // Enough for both halves of the map from a code to a point, which a hash chooses
  for (uint8_t i = 0; i < 16; ++i) {
    failed |= dump_code_pairing(SessionId{i, 0x5e}, device, bridge,
                                std::string(i == 0 ? "correct horse 4711" : "204816"));
  }
  failed |= dump_sealed(bridge_private, kSealedBackupKey, key.bytes);
  failed |= dump_sealed(bridge_private, kSealedMqttLogin,
                        write_mqtt_login({"192.0.2.7", 1883, "bridges", "battery staple"}));
  return failed | dump_frame(key, Header{PacketType::Report, device, Seq{3, 41}, 7, 0x5a17, 2}, report) |
         dump_frame(key, Header{PacketType::Ack, bridge, Seq{0x01000000, 0xfffffffe}, 3, 0x5a17, 0}, ack) |
         dump_pairing(device_private, bridge_private, device, bridge, "") |
         dump_pairing(device_private, bridge_private, device, bridge, "correct horse 4711");
}
