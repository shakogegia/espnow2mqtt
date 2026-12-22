#pragma once

#include <array>
#include <cstdint>

#include "espnow2mqtt/bytes.h"
#include "espnow2mqtt/protocol.h"

namespace e2m {

using Nonce = std::array<uint8_t, 13>;
using PublicKey = std::array<uint8_t, 32>;
using PrivateKey = std::array<uint8_t, 32>;
using SharedSecret = std::array<uint8_t, 32>;
using Digest = std::array<uint8_t, 32>;

struct KeyPair {
  PrivateKey private_key;
  PublicKey public_key;
};

// AES-128-CCM with a kTagSize tag. The sealed form is ciphertext then tag.
Result<Bytes> ccm_seal(const Key& key, const Nonce& nonce, ByteView aad, ByteView plaintext);
Result<Bytes> ccm_open(const Key& key, const Nonce& nonce, ByteView aad, ByteView sealed);

// X25519, RFC 7748. The key pair comes from the platform's random generator.
Result<KeyPair> generate_key_pair();
Result<PublicKey> public_key_of(const PrivateKey& key);
Result<SharedSecret> shared_secret(const PrivateKey& own, const PublicKey& peer);

Result<Digest> hmac_sha256(ByteView key, ByteView message);

}  // namespace e2m
