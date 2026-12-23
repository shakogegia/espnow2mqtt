#pragma once

#include "espnow2mqtt/crypto.h"

// Signs firmware for the tests, as tools/ota.py does for real.
class Signer {
 public:
  Signer();
  ~Signer();
  Signer(const Signer&) = delete;
  Signer& operator=(const Signer&) = delete;

  e2m::SigningKey public_key() const;
  e2m::Signature sign(e2m::ByteView message) const;

 private:
  uint32_t key_ = 0;
};
