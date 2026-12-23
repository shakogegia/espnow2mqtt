#include "signer.h"

#include <psa/crypto.h>

#include <cstdio>
#include <cstdlib>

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
