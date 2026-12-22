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

using Confirm = std::array<uint8_t, 8>;

// The payload of PairResp. PairReq is just the device's public key.
struct PairResp {
  PublicKey device;  // from the PairReq, so that the device can match it
  PublicKey bridge;
  Confirm confirm;
};

Bytes encode(const PairResp& response);
Result<PairResp> decode_pair_resp(ByteView payload);
Result<PublicKey> decode_pair_req(ByteView payload);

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

// Takes the same time for every difference.
bool same_confirm(const Confirm& a, const Confirm& b);

}  // namespace e2m
