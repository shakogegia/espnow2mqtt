#include "espnow2mqtt/crypto.h"

// PSA is the one crypto API that both mbedTLS 3.6 (Arduino, host tests) and
// mbedTLS 4 (ESP-IDF 6, which ESPHome uses) make public.
#include <psa/crypto.h>

namespace e2m {
namespace {

constexpr psa_algorithm_t kAlgorithm = PSA_ALG_AEAD_WITH_SHORTENED_TAG(PSA_ALG_CCM, kTagSize);

class ImportedKey {
 public:
  ImportedKey(const Key& key, psa_key_usage_t usage) {
    if (psa_crypto_init() != PSA_SUCCESS) return;
    psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attributes, PSA_KEY_TYPE_AES);
    psa_set_key_bits(&attributes, 128);
    psa_set_key_usage_flags(&attributes, usage);
    psa_set_key_algorithm(&attributes, kAlgorithm);
    imported_ =
        psa_import_key(&attributes, key.bytes.data(), key.bytes.size(), &id_) == PSA_SUCCESS;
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
  ImportedKey imported(key, PSA_KEY_USAGE_ENCRYPT);
  if (!imported) return Error::CryptoFailed;
  Bytes out(plaintext.size() + kTagSize);
  size_t written = 0;
  psa_status_t status = psa_aead_encrypt(imported.id(), kAlgorithm, nonce.data(), nonce.size(),
                                         aad.data(), aad.size(), plaintext.data(),
                                         plaintext.size(), out.data(), out.size(), &written);
  if (status != PSA_SUCCESS || written != out.size()) return Error::CryptoFailed;
  return out;
}

Result<Bytes> ccm_open(const Key& key, const Nonce& nonce, ByteView aad, ByteView sealed) {
  if (sealed.size() < kTagSize) return Error::Truncated;
  ImportedKey imported(key, PSA_KEY_USAGE_DECRYPT);
  if (!imported) return Error::CryptoFailed;
  Bytes out(sealed.size() - kTagSize);
  size_t written = 0;
  psa_status_t status = psa_aead_decrypt(imported.id(), kAlgorithm, nonce.data(), nonce.size(),
                                         aad.data(), aad.size(), sealed.data(), sealed.size(),
                                         out.data(), out.size(), &written);
  if (status == PSA_ERROR_INVALID_SIGNATURE) return Error::AuthFailed;
  if (status != PSA_SUCCESS || written != out.size()) return Error::CryptoFailed;
  return out;
}

}  // namespace e2m
