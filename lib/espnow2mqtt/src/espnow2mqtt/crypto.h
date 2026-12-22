#pragma once

#include <array>
#include <cstdint>

#include "espnow2mqtt/bytes.h"
#include "espnow2mqtt/protocol.h"

namespace e2m {

using Nonce = std::array<uint8_t, 13>;

// AES-128-CCM with a kTagSize tag. The sealed form is ciphertext then tag.
Result<Bytes> ccm_seal(const Key& key, const Nonce& nonce, ByteView aad, ByteView plaintext);
Result<Bytes> ccm_open(const Key& key, const Nonce& nonce, ByteView aad, ByteView sealed);

}  // namespace e2m
