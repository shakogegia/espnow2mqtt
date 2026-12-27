#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include "espnow2mqtt/bytes.h"
#include "espnow2mqtt/protocol.h"

namespace e2m {

using Nonce = std::array<uint8_t, 13>;
using PublicKey = std::array<uint8_t, 32>;
using PrivateKey = std::array<uint8_t, 32>;
using SharedSecret = std::array<uint8_t, 32>;
using Digest = std::array<uint8_t, 32>;
using LongDigest = std::array<uint8_t, 64>;  // of SHA-512
using SigningKey = std::array<uint8_t, 65>;  // the public key: 0x04, then X and Y
using Signature = std::array<uint8_t, 64>;   // r and s

struct KeyPair {
  PrivateKey private_key;
  PublicKey public_key;
};

// AES-128-CCM with a kTagSize tag. The sealed form is ciphertext then tag.
Result<Bytes> ccm_seal(const Key& key, const Nonce& nonce, ByteView aad, ByteView plaintext);
Result<Bytes> ccm_open(const Key& key, const Nonce& nonce, ByteView aad, ByteView sealed);

// X25519, RFC 7748. The private keys come from the platform's random generator.
Result<PrivateKey> generate_private_key();
Result<KeyPair> generate_key_pair();
Result<PublicKey> public_key_of(const PrivateKey& key);
Result<SharedSecret> shared_secret(const PrivateKey& own, const PublicKey& peer);

Result<Digest> hmac_sha256(ByteView key, ByteView message);
Result<LongDigest> sha512(ByteView message);

// ECDSA with P-256 and SHA-256. AuthFailed if the signature is wrong.
Result<void> verify(const SigningKey& key, ByteView message, const Signature& signature);

// SHA-256 of data that comes in pieces.
class Sha256 {
 public:
  Sha256();
  ~Sha256();
  Sha256(Sha256&&) noexcept;
  Sha256& operator=(Sha256&&) noexcept;

  void add(ByteView data);
  // Ends it. Fails if any step did.
  Result<Digest> finish();

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace e2m
