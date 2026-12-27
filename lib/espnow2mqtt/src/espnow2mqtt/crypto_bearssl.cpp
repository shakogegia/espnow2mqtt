#include "espnow2mqtt/crypto.h"

// The same functions as crypto.cpp, for the ESP8266. Its Arduino core has
// BearSSL and no mbedTLS. test/esp8266 runs the tests of crypto.h on it.
#ifdef ESP8266

#include <StackThunk.h>
#include <bearssl/bearssl.h>

#include <algorithm>
#include <memory>

#include "espnow2mqtt/random.h"

// X25519. m15 needs only 16-bit multiplications, which the ESP8266 has in
// hardware. It sets the fixed bits of the private key itself, as mbedTLS does.
extern "C" {
uint32_t e2m_x25519(uint8_t* point, const uint8_t* scalar) {
  return br_ec_c25519_m15.mul(point, 32, scalar, 32, BR_EC_curve25519);
}
uint32_t thunk_e2m_x25519(uint8_t* point, const uint8_t* scalar);
make_stack_thunk(e2m_x25519)

// ECDSA with P-256, also with 16-bit multiplications.
uint32_t e2m_ecdsa_verify(const uint8_t* hash, const br_ec_public_key* key, const uint8_t* signature) {
  return br_ecdsa_i15_vrfy_raw(&br_ec_p256_m15, hash, br_sha256_SIZE, key, signature, 64);
}
uint32_t thunk_e2m_ecdsa_verify(const uint8_t* hash, const br_ec_public_key* key,
                                const uint8_t* signature);
make_stack_thunk(e2m_ecdsa_verify)

uint32_t e2m_sha512(const uint8_t* data, size_t size, uint8_t* out) {
  br_sha512_context context;
  br_sha512_init(&context);
  br_sha512_update(&context, data, size);
  br_sha512_out(&context, out);
  return 1;
}
uint32_t thunk_e2m_sha512(const uint8_t* data, size_t size, uint8_t* out);
make_stack_thunk(e2m_sha512)

uint32_t e2m_hmac_sha256(const e2m::ByteView* key, const e2m::ByteView* message, uint8_t* out) {
  br_hmac_key_context key_context;
  br_hmac_key_init(&key_context, &br_sha256_vtable, key->data(), key->size());
  br_hmac_context context;
  br_hmac_init(&context, &key_context, 0);
  br_hmac_update(&context, message->data(), message->size());
  return br_hmac_out(&context, out);
}
uint32_t thunk_e2m_hmac_sha256(const e2m::ByteView* key, const e2m::ByteView* message, uint8_t* out);
make_stack_thunk(e2m_hmac_sha256)
}

namespace e2m {
namespace {

// This BearSSL takes private keys with the first byte last. BearSSL 0.6 took them
// as RFC 7748 has them, so a change of version here needs a run of the tests.
PrivateKey reversed(const PrivateKey& key) {
  PrivateKey out;
  std::reverse_copy(key.begin(), key.end(), out.begin());
  return out;
}

// It needs 2.7 KB of stack, and a sketch has only 4 KB in all. So it runs on the
// second stack that the core has for BearSSL, which exists only meanwhile.
bool multiply(PublicKey& point, const PrivateKey& key) {
  const PrivateKey scalar = reversed(key);
  stack_thunk_add_ref();
  const bool ok = thunk_e2m_x25519(point.data(), scalar.data());
  stack_thunk_del_ref();
  return ok;
}

// AES-CCM with BearSSL's constant-time AES.
class Ccm {
 public:
  Ccm(const Key& key, const Nonce& nonce, ByteView aad, size_t data_size) {
    br_aes_ct_ctrcbc_init(&aes_, key.bytes.data(), key.bytes.size());
    br_ccm_init(&ccm_, &aes_.vtable);
    ready_ = br_ccm_reset(&ccm_, nonce.data(), nonce.size(), aad.size(), data_size, kTagSize);
    if (!ready_) return;
    br_ccm_aad_inject(&ccm_, aad.data(), aad.size());
    br_ccm_flip(&ccm_);
  }
  Ccm(const Ccm&) = delete;  // ccm_ points to aes_
  Ccm& operator=(const Ccm&) = delete;

  explicit operator bool() const { return ready_; }
  void encrypt(uint8_t* data, size_t size) { br_ccm_run(&ccm_, 1, data, size); }
  void decrypt(uint8_t* data, size_t size) { br_ccm_run(&ccm_, 0, data, size); }
  void get_tag(uint8_t* tag) { br_ccm_get_tag(&ccm_, tag); }
  bool check_tag(const uint8_t* tag) { return br_ccm_check_tag(&ccm_, tag); }

 private:
  br_aes_ct_ctrcbc_keys aes_;
  br_ccm_context ccm_;
  bool ready_ = false;
};

}  // namespace

Result<Bytes> ccm_seal(const Key& key, const Nonce& nonce, ByteView aad, ByteView plaintext) {
  Ccm ccm(key, nonce, aad, plaintext.size());
  if (!ccm) return Error::CryptoFailed;
  Bytes out(plaintext.size() + kTagSize);
  std::copy_n(plaintext.data(), plaintext.size(), out.data());
  ccm.encrypt(out.data(), plaintext.size());
  ccm.get_tag(out.data() + plaintext.size());
  return out;
}

Result<Bytes> ccm_open(const Key& key, const Nonce& nonce, ByteView aad, ByteView sealed) {
  if (sealed.size() < kTagSize) return Error::Truncated;
  const size_t size = sealed.size() - kTagSize;
  Ccm ccm(key, nonce, aad, size);
  if (!ccm) return Error::CryptoFailed;
  Bytes out(sealed.data(), sealed.data() + size);
  ccm.decrypt(out.data(), size);
  if (!ccm.check_tag(sealed.data() + size)) return Error::AuthFailed;
  return out;
}

Result<PrivateKey> generate_private_key() {
  PrivateKey key;
  if (!fill_random(key.data(), key.size())) return Error::CryptoFailed;
  return key;
}

Result<KeyPair> generate_key_pair() {
  Result<PrivateKey> private_key = generate_private_key();
  if (!private_key) return private_key.error();
  Result<PublicKey> public_key = public_key_of(*private_key);
  if (!public_key) return public_key.error();
  return KeyPair{*private_key, *public_key};
}

Result<PublicKey> public_key_of(const PrivateKey& key) {
  PublicKey point = {9};  // the base point of RFC 7748
  if (!multiply(point, key)) return Error::CryptoFailed;
  return point;
}

Result<SharedSecret> shared_secret(const PrivateKey& own, const PublicKey& peer) {
  SharedSecret out = peer;
  if (!multiply(out, own)) return Error::CryptoFailed;
  // A public key of low order makes the secret zero, and BearSSL accepts it.
  uint8_t any = 0;
  for (const uint8_t byte : out) any |= byte;
  if (any == 0) return Error::CryptoFailed;
  return out;
}

// Both hashes run on the second stack too, because a pairing has little left of the first
// one when it derives its keys.
Result<Digest> hmac_sha256(ByteView key, ByteView message) {
  Digest out;
  stack_thunk_add_ref();
  const size_t size = thunk_e2m_hmac_sha256(&key, &message, out.data());
  stack_thunk_del_ref();
  if (size != out.size()) return Error::CryptoFailed;
  return out;
}

Result<LongDigest> sha512(ByteView message) {
  LongDigest out;
  stack_thunk_add_ref();
  thunk_e2m_sha512(message.data(), message.size(), out.data());
  stack_thunk_del_ref();
  return out;
}

// It needs the second stack, as X25519 does.
Result<void> verify(const SigningKey& key, ByteView message, const Signature& signature) {
  br_sha256_context hash;
  br_sha256_init(&hash);
  br_sha256_update(&hash, message.data(), message.size());
  Digest digest;
  br_sha256_out(&hash, digest.data());
  SigningKey point = key;  // BearSSL's struct lacks const
  const br_ec_public_key public_key{BR_EC_secp256r1, point.data(), point.size()};
  stack_thunk_add_ref();
  const bool ok = thunk_e2m_ecdsa_verify(digest.data(), &public_key, signature.data());
  stack_thunk_del_ref();
  if (!ok) return Error::AuthFailed;
  return {};
}

struct Sha256::State {
  br_sha256_context context;
};
Sha256::Sha256() : state_(std::make_unique<State>()) { br_sha256_init(&state_->context); }
Sha256::~Sha256() = default;
Sha256::Sha256(Sha256&&) noexcept = default;
Sha256& Sha256::operator=(Sha256&&) noexcept = default;
void Sha256::add(ByteView data) {
  br_sha256_update(&state_->context, data.data(), data.size());
}
Result<Digest> Sha256::finish() {
  Digest out;
  br_sha256_out(&state_->context, out.data());
  return out;
}

}  // namespace e2m

#endif
