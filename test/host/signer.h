#pragma once

#include <string_view>

#include "espnow2mqtt/crypto.h"
#include "espnow2mqtt/firmware.h"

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

// What tools/sign_firmware.py says about a firmware of the bridge, and what it puts behind it.
e2m::Manifest bridge_manifest(const e2m::Bytes& image, std::string_view version);
e2m::Bytes sealed(const e2m::Bytes& image, e2m::Manifest manifest, const Signer& signer);
