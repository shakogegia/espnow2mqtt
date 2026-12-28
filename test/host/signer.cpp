#include "signer.h"

#include <psa/crypto.h>

#include <cstdio>
#include <cstdlib>

#include "espnow2mqtt/bridge_firmware.h"

using namespace e2m;

namespace {

constexpr psa_algorithm_t kAlgorithm = PSA_ALG_ECDSA(PSA_ALG_SHA_256);

void must(psa_status_t status) {
  if (status == PSA_SUCCESS) return;
  std::printf("the signer failed with %d\n", static_cast<int>(status));
  std::abort();
}

}  // namespace

Signer::Signer() {
  psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&attributes, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
  psa_set_key_bits(&attributes, 256);
  psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_SIGN_MESSAGE);
  psa_set_key_algorithm(&attributes, kAlgorithm);
  must(psa_crypto_init());
  must(psa_generate_key(&attributes, &key_));
}

Signer::~Signer() { psa_destroy_key(key_); }

SigningKey Signer::public_key() const {
  SigningKey out{};
  size_t written = 0;
  must(psa_export_public_key(key_, out.data(), out.size(), &written));
  return out;
}

Signature Signer::sign(ByteView message) const {
  Signature out{};
  size_t written = 0;
  must(psa_sign_message(key_, kAlgorithm, message.data(), message.size(), out.data(), out.size(),
                         &written));
  return out;
}

Manifest bridge_manifest(const Bytes& image, std::string_view version) {
  Manifest m;
  m.product = "bridge_usb";
  m.version = version;
  m.build = build_of_version(version);
  m.size = static_cast<uint32_t>(image.size());
  Sha256 hash;
  hash.add(image);
  m.sha256 = *hash.finish();
  return m;
}

Bytes sealed(const Bytes& image, Manifest manifest, const Signer& signer) {
  Bytes signed_part = *encode(manifest);
  signed_part.resize(signed_part.size() - manifest.signature.size());
  manifest.signature = signer.sign(signed_part);
  const Bytes encoded = *encode(manifest);
  Bytes out = image;
  out.push_back(static_cast<uint8_t>(encoded.size()));
  out.insert(out.end(), encoded.begin(), encoded.end());
  return out;
}
