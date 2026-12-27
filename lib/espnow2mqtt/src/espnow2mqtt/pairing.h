#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

#include "espnow2mqtt/bytes.h"
#include "espnow2mqtt/crypto.h"
#include "espnow2mqtt/protocol.h"

namespace e2m {

constexpr size_t kMaxPairingCode = 32;
// PairResp has a proof that anyone can try codes against at home, so a shorter code is only
// for CodePairReq, where each try takes another exchange.
constexpr size_t kMinCodeForPairResp = 16;

using Confirm = std::array<uint8_t, 8>;
using CodeConfirm = std::array<uint8_t, 16>;
using SessionId = std::array<uint8_t, 16>;

// What a device says in the peer_epoch of its PairReq, which older bridges ignore.
enum class CodeSupport : uint32_t {
  Unknown = 0,  // from before CodePairReq. It may have a code
  NoCode = 1,
  HasCode = 2,  // it sends CodePairReq too, and this one is for older bridges
};

// The payload of PairResp. PairReq is just the device's public key.
struct PairResp {
  PublicKey device;  // from the PairReq, so that the device can match it
  PublicKey bridge;
  Confirm confirm;
};

Bytes encode(const PairResp& response);
Result<PairResp> decode_pair_resp(ByteView payload);
Result<PublicKey> decode_pair_req(ByteView payload);

// Pairing with a code, by CPace. The device chooses the session.
struct CodePairReq {
  SessionId session;
  PublicKey device;
};

struct CodePairResp {
  PublicKey device;  // from the CodePairReq, so that the device can match it
  PublicKey bridge;
  CodeConfirm confirm;
};

Bytes encode(const CodePairReq& request);
Bytes encode(const CodePairResp& response);
Result<CodePairReq> decode_code_pair_req(ByteView payload);
Result<CodePairResp> decode_code_pair_resp(ByteView payload);

// Everything that both sides must agree on.
struct PairingTranscript {
  PublicKey device_key;
  PublicKey bridge_key;
  Mac device;
  Mac bridge;
  std::string code;  // empty for open pairing
};

struct PairingResult {
  Key key;
  Confirm confirm;  // proves that the bridge knows the secret and the code
};

Result<PairingResult> derive_pairing(const SharedSecret& shared,
                                     const PairingTranscript& transcript);

struct CodePairingResult {
  Key key;
  CodeConfirm confirm;  // proves that the bridge knows the code
};

// The key pair of either side. It only works with the other side if that has the same code.
Result<KeyPair> code_key_pair(const std::string& code, const SessionId& session, const Mac& device);
Result<CodePairingResult> derive_code_pairing(const SharedSecret& shared,
                                              const CodePairReq& request, const PublicKey& bridge_key,
                                              const Mac& bridge);

// Takes the same time for every difference.
template <size_t N>
bool same_confirm(const std::array<uint8_t, N>& a, const std::array<uint8_t, N>& b) {
  uint8_t difference = 0;
  for (size_t i = 0; i < N; ++i) difference |= a[i] ^ b[i];
  return difference == 0;
}

}  // namespace e2m
