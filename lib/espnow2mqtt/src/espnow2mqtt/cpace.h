#pragma once

#include <array>

#include "espnow2mqtt/bytes.h"
#include "espnow2mqtt/crypto.h"

namespace e2m {

// CPace with X25519 and SHA-512, as in draft-irtf-cfrg-cpace-21. Two sides that know the
// same password get the same secret. Whoever doesn't know it can try one password for each
// exchange, and learns nothing from it to try more at home.

// The point that takes the place of X25519's base point. `channel` names what the exchange
// is for, and `session` is different each time.
Result<PublicKey> cpace_generator(ByteView password, ByteView channel, ByteView session);

// A new private key and the public one that belongs to it. Use it for one exchange only.
Result<KeyPair> cpace_key_pair(const PublicKey& generator);

struct CpaceTranscript {
  ByteView session;
  PublicKey first;  // of the side that sent the first message
  ByteView first_data;
  PublicKey second;
  ByteView second_data;
};

struct CpaceResult {
  LongDigest secret;      // the draft calls it ISK. Derive keys from it
  Digest second_confirm;  // proves that the second side has the secret
};

// `shared` is shared_secret() of the own private key and the other public one.
Result<CpaceResult> cpace_finish(const SharedSecret& shared, const CpaceTranscript& transcript);

}  // namespace e2m
