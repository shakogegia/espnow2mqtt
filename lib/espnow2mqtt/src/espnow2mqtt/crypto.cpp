#include "espnow2mqtt/crypto.h"

// The ESP8266 has no mbedTLS. See crypto_bearssl.cpp.
#ifndef ESP8266

// PSA is the one crypto API that both mbedTLS 3.6 (Arduino, host tests) and
// mbedTLS 4 (ESP-IDF 6, which ESPHome uses) make public.
#include <psa/crypto.h>

namespace e2m {
namespace {

constexpr psa_algorithm_t kCcm = PSA_ALG_AEAD_WITH_SHORTENED_TAG(PSA_ALG_CCM, kTagSize);
constexpr psa_algorithm_t kHmac = PSA_ALG_HMAC(PSA_ALG_SHA_256);
constexpr psa_key_type_t kX25519 = PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_MONTGOMERY);

class ImportedKey {
 public:
  ImportedKey(psa_key_type_t type, psa_algorithm_t algorithm, psa_key_usage_t usage,
              ByteView key) {
    if (psa_crypto_init() != PSA_SUCCESS) return;
    psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attributes, type);
    psa_set_key_usage_flags(&attributes, usage);
    psa_set_key_algorithm(&attributes, algorithm);
    imported_ = psa_import_key(&attributes, key.data(), key.size(), &id_) == PSA_SUCCESS;
  }
  ~ImportedKey() {
    if (imported_) psa_destroy_key(id_);
  }
  ImportedKey(const ImportedKey&) = delete;
  ImportedKey& operator=(const ImportedKey&) = delete;

  explicit operator bool() const { return imported_; }
  psa_key_id_t id() const { return id_; }

 private:
  psa_key_id_t id_ = PSA_KEY_ID_NULL;
  bool imported_ = false;
};

}  // namespace

Result<Bytes> ccm_seal(const Key& key, const Nonce& nonce, ByteView aad, ByteView plaintext) {
  ImportedKey imported(PSA_KEY_TYPE_AES, kCcm, PSA_KEY_USAGE_ENCRYPT, key.bytes);
  if (!imported) return Error::CryptoFailed;
  Bytes out(plaintext.size() + kTagSize);
  size_t written = 0;
  psa_status_t status = psa_aead_encrypt(imported.id(), kCcm, nonce.data(), nonce.size(),
                                         aad.data(), aad.size(), plaintext.data(),
                                         plaintext.size(), out.data(), out.size(), &written);
  if (status != PSA_SUCCESS || written != out.size()) return Error::CryptoFailed;
  return out;
}

Result<Bytes> ccm_open(const Key& key, const Nonce& nonce, ByteView aad, ByteView sealed) {
  if (sealed.size() < kTagSize) return Error::Truncated;
  ImportedKey imported(PSA_KEY_TYPE_AES, kCcm, PSA_KEY_USAGE_DECRYPT, key.bytes);
  if (!imported) return Error::CryptoFailed;
  Bytes out(sealed.size() - kTagSize);
  size_t written = 0;
  psa_status_t status = psa_aead_decrypt(imported.id(), kCcm, nonce.data(), nonce.size(),
                                         aad.data(), aad.size(), sealed.data(), sealed.size(),
                                         out.data(), out.size(), &written);
  if (status == PSA_ERROR_INVALID_SIGNATURE) return Error::AuthFailed;
  if (status != PSA_SUCCESS || written != out.size()) return Error::CryptoFailed;
  return out;
}

Result<KeyPair> generate_key_pair() {
  KeyPair pair;
  if (psa_crypto_init() != PSA_SUCCESS ||
      psa_generate_random(pair.private_key.data(), pair.private_key.size()) != PSA_SUCCESS) {
    return Error::CryptoFailed;
  }
  Result<PublicKey> public_key = public_key_of(pair.private_key);
  if (!public_key) return public_key.error();
  pair.public_key = *public_key;
  return pair;
}

Result<PublicKey> public_key_of(const PrivateKey& key) {
  ImportedKey imported(kX25519, PSA_ALG_ECDH, PSA_KEY_USAGE_DERIVE, key);
  if (!imported) return Error::CryptoFailed;
  PublicKey out;
  size_t written = 0;
  psa_status_t status = psa_export_public_key(imported.id(), out.data(), out.size(), &written);
  if (status != PSA_SUCCESS || written != out.size()) return Error::CryptoFailed;
  return out;
}

Result<SharedSecret> shared_secret(const PrivateKey& own, const PublicKey& peer) {
  ImportedKey imported(kX25519, PSA_ALG_ECDH, PSA_KEY_USAGE_DERIVE, own);
  if (!imported) return Error::CryptoFailed;
  SharedSecret out;
  size_t written = 0;
  psa_status_t status = psa_raw_key_agreement(PSA_ALG_ECDH, imported.id(), peer.data(),
                                              peer.size(), out.data(), out.size(), &written);
  if (status != PSA_SUCCESS || written != out.size()) return Error::CryptoFailed;
  return out;
}

Result<Digest> hmac_sha256(ByteView key, ByteView message) {
  ImportedKey imported(PSA_KEY_TYPE_HMAC, kHmac, PSA_KEY_USAGE_SIGN_MESSAGE, key);
  if (!imported) return Error::CryptoFailed;
  Digest out;
  size_t written = 0;
  psa_status_t status = psa_mac_compute(imported.id(), kHmac, message.data(), message.size(),
                                        out.data(), out.size(), &written);
  if (status != PSA_SUCCESS || written != out.size()) return Error::CryptoFailed;
  return out;
}

}  // namespace e2m

#endif
