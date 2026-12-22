#include "espnow2mqtt/crypto.h"

#include <mbedtls/ccm.h>

namespace e2m {
namespace {

class Ccm {
 public:
  Ccm() { mbedtls_ccm_init(&ctx_); }
  ~Ccm() { mbedtls_ccm_free(&ctx_); }
  Ccm(const Ccm&) = delete;
  Ccm& operator=(const Ccm&) = delete;

  bool set_key(const Key& key) {
    return mbedtls_ccm_setkey(&ctx_, MBEDTLS_CIPHER_ID_AES, key.bytes.data(), 128) == 0;
  }

  mbedtls_ccm_context* get() { return &ctx_; }

 private:
  mbedtls_ccm_context ctx_;
};

}  // namespace

Result<Bytes> ccm_seal(const Key& key, const Nonce& nonce, ByteView aad, ByteView plaintext) {
  Ccm ccm;
  if (!ccm.set_key(key)) return Error::CryptoFailed;
  Bytes out(plaintext.size() + kTagSize);
  int rc = mbedtls_ccm_encrypt_and_tag(ccm.get(), plaintext.size(), nonce.data(), nonce.size(),
                                       aad.data(), aad.size(), plaintext.data(), out.data(),
                                       out.data() + plaintext.size(), kTagSize);
  if (rc != 0) return Error::CryptoFailed;
  return out;
}

Result<Bytes> ccm_open(const Key& key, const Nonce& nonce, ByteView aad, ByteView sealed) {
  if (sealed.size() < kTagSize) return Error::Truncated;
  Ccm ccm;
  if (!ccm.set_key(key)) return Error::CryptoFailed;
  size_t size = sealed.size() - kTagSize;
  Bytes out(size);
  int rc = mbedtls_ccm_auth_decrypt(ccm.get(), size, nonce.data(), nonce.size(), aad.data(),
                                    aad.size(), sealed.data(), out.data(), sealed.data() + size,
                                    kTagSize);
  if (rc != 0) return Error::AuthFailed;
  return out;
}

}  // namespace e2m
