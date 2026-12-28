#include "espnow2mqtt/crypto.h"

// The ESP8266 has no mbedTLS. See crypto_bearssl.cpp.
#ifndef ESP8266

// PSA is the one crypto API that both mbedTLS 3.6 (Arduino, host tests) and
// mbedTLS 4 (ESP-IDF 6, which ESPHome uses) make public.
#include <psa/crypto.h>

#include <algorithm>

#include "espnow2mqtt/random.h"

namespace e2m {
namespace {

constexpr psa_algorithm_t kCcm = PSA_ALG_AEAD_WITH_SHORTENED_TAG(PSA_ALG_CCM, kTagSize);
constexpr psa_algorithm_t kHmac = PSA_ALG_HMAC(PSA_ALG_SHA_256);
constexpr psa_algorithm_t kEcdsa = PSA_ALG_ECDSA(PSA_ALG_SHA_256);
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

// AES-CCM is a CBC-MAC and AES-CTR (RFC 3610). mbedTLS gives the AES hardware one block of 16
// bytes at a time for both, which takes more than a millisecond for a long frame. As CBC and
// CTR, the hardware gets all blocks at once.
constexpr size_t kBlock = 16;
constexpr size_t kLongMessage = 256;  // shorter ones take as long either way

// Encrypts the blocks in place. False if this chip or its settings can't.
bool encrypt_blocks(const Key& key, psa_algorithm_t mode, const std::array<uint8_t, kBlock>& iv,
                    Bytes& data) {
  ImportedKey imported(PSA_KEY_TYPE_AES, mode, PSA_KEY_USAGE_ENCRYPT, key.bytes);
  psa_cipher_operation_t operation = PSA_CIPHER_OPERATION_INIT;
  size_t written = 0, rest = 0;
  const bool worked =
      imported && psa_cipher_encrypt_setup(&operation, imported.id(), mode) == PSA_SUCCESS &&
      psa_cipher_set_iv(&operation, iv.data(), iv.size()) == PSA_SUCCESS &&
      psa_cipher_update(&operation, data.data(), data.size(), data.data(), data.size(),
                        &written) == PSA_SUCCESS &&
      psa_cipher_finish(&operation, data.data() + written, data.size() - written, &rest) ==
          PSA_SUCCESS &&
      written + rest == data.size();
  psa_cipher_abort(&operation);
  return worked;
}

// The first block of the CBC-MAC and of CTR: flags, the nonce and a number of two bytes.
std::array<uint8_t, kBlock> first_block(uint8_t flags, const Nonce& nonce, size_t number) {
  static_assert(std::tuple_size_v<Nonce> == kBlock - 3);
  std::array<uint8_t, kBlock> block{flags};
  std::copy(nonce.begin(), nonce.end(), block.begin() + 1);
  block[kBlock - 2] = static_cast<uint8_t>(number >> 8);
  block[kBlock - 1] = static_cast<uint8_t>(number);
  return block;
}

using LongTag = std::array<uint8_t, kBlock>;  // only the first kTagSize bytes count

std::optional<LongTag> cbc_mac(const Key& key, const Nonce& nonce, ByteView aad,
                               ByteView plaintext) {
  const auto whole = [](size_t size) { return (size + kBlock - 1) / kBlock * kBlock; };
  constexpr uint8_t kFlags = 0x40 | (kTagSize - 2) / 2 << 3 | 1;  // aad, tag size, 2 bytes of length
  const auto start = first_block(kFlags, nonce, plaintext.size());
  Bytes data;
  data.reserve(kBlock + whole(2 + aad.size()) + whole(plaintext.size()));
  data.insert(data.end(), start.begin(), start.end());
  data.push_back(static_cast<uint8_t>(aad.size() >> 8));
  data.push_back(static_cast<uint8_t>(aad.size()));
  data.insert(data.end(), aad.begin(), aad.end());
  data.resize(whole(data.size()));
  data.insert(data.end(), plaintext.begin(), plaintext.end());
  data.resize(whole(data.size()));
  if (!encrypt_blocks(key, PSA_ALG_CBC_NO_PADDING, {}, data)) return std::nullopt;
  LongTag tag;
  std::copy(data.end() - kBlock, data.end(), tag.begin());
  return tag;
}

// The tag gets the key stream's first block, and the text the ones after it. The same again
// decrypts both.
std::optional<Bytes> ctr(const Key& key, const Nonce& nonce, ByteView tag, ByteView text) {
  Bytes data(tag.begin(), tag.end());
  data.reserve(kBlock + text.size());
  data.resize(kBlock);
  data.insert(data.end(), text.begin(), text.end());
  if (!encrypt_blocks(key, PSA_ALG_CTR, first_block(1, nonce, 0), data)) return std::nullopt;
  return data;
}

bool is_long(ByteView aad, ByteView text) {
  // The sizes that fit in two bytes. An empty aad would leave out its block.
  return text.size() >= kLongMessage && text.size() <= 0xFFFF && aad.size() > 0 &&
         aad.size() < 0xFF00;
}

std::optional<Bytes> seal_long(const Key& key, const Nonce& nonce, ByteView aad,
                               ByteView plaintext) {
  const std::optional<LongTag> tag = cbc_mac(key, nonce, aad, plaintext);
  if (!tag) return std::nullopt;
  std::optional<Bytes> out = ctr(key, nonce, *tag, plaintext);
  if (!out) return std::nullopt;
  // The ciphertext goes first
  std::rotate(out->begin(), out->begin() + kBlock, out->end());
  out->resize(plaintext.size() + kTagSize);
  return out;
}

std::optional<Result<Bytes>> open_long(const Key& key, const Nonce& nonce, ByteView aad,
                                       ByteView sealed) {
  const size_t size = sealed.size() - kTagSize;
  std::optional<Bytes> out = ctr(key, nonce, sealed.skip(size), sealed.first(size));
  if (!out) return std::nullopt;
  const std::optional<LongTag> tag = cbc_mac(key, nonce, aad, ByteView(*out).skip(kBlock));
  if (!tag) return std::nullopt;
  // In the same time for each wrong tag
  uint8_t wrong = 0;
  for (size_t i = 0; i < kTagSize; ++i) wrong |= (*tag)[i] ^ (*out)[i];
  if (wrong != 0) return Result<Bytes>(Error::AuthFailed);
  out->erase(out->begin(), out->begin() + kBlock);
  return Result<Bytes>(std::move(*out));
}

}  // namespace

Result<Bytes> ccm_seal(const Key& key, const Nonce& nonce, ByteView aad, ByteView plaintext) {
  if (is_long(aad, plaintext)) {
    if (std::optional<Bytes> sealed = seal_long(key, nonce, aad, plaintext)) {
      return std::move(*sealed);
    }
  }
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
  if (is_long(aad, sealed.first(sealed.size() - kTagSize))) {
    if (std::optional<Result<Bytes>> opened = open_long(key, nonce, aad, sealed)) {
      return std::move(*opened);
    }
  }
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

bool fill_random(uint8_t* out, size_t size) {
  return psa_crypto_init() == PSA_SUCCESS && psa_generate_random(out, size) == PSA_SUCCESS;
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
  // A public key of low order makes the secret zero. Then anybody knows it, also without the
  // pairing code. mbedTLS refuses it already, but this must not depend on its version.
  uint8_t any = 0;
  for (const uint8_t byte : out) any |= byte;
  if (any == 0) return Error::CryptoFailed;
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

Result<LongDigest> sha512(ByteView message) {
  LongDigest out;
  size_t written = 0;
  if (psa_crypto_init() != PSA_SUCCESS ||
      psa_hash_compute(PSA_ALG_SHA_512, message.data(), message.size(), out.data(), out.size(),
                       &written) != PSA_SUCCESS ||
      written != out.size()) {
    return Error::CryptoFailed;
  }
  return out;
}

Result<void> verify(const SigningKey& key, ByteView message, const Signature& signature) {
  ImportedKey imported(PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1), kEcdsa,
                       PSA_KEY_USAGE_VERIFY_MESSAGE, key);
  if (!imported) return Error::BadKey;
  psa_status_t status = psa_verify_message(imported.id(), kEcdsa, message.data(), message.size(),
                                           signature.data(), signature.size());
  if (status == PSA_ERROR_INVALID_SIGNATURE) return Error::AuthFailed;
  if (status != PSA_SUCCESS) return Error::CryptoFailed;
  return {};
}

struct Sha256::State {
  psa_hash_operation_t operation = PSA_HASH_OPERATION_INIT;
  bool ok = false;

  ~State() { psa_hash_abort(&operation); }
};

Sha256::Sha256() : state_(std::make_unique<State>()) {
  state_->ok = psa_crypto_init() == PSA_SUCCESS &&
               psa_hash_setup(&state_->operation, PSA_ALG_SHA_256) == PSA_SUCCESS;
}
Sha256::~Sha256() = default;
Sha256::Sha256(Sha256&&) noexcept = default;
Sha256& Sha256::operator=(Sha256&&) noexcept = default;

void Sha256::add(ByteView data) {
  state_->ok =
      state_->ok && psa_hash_update(&state_->operation, data.data(), data.size()) == PSA_SUCCESS;
}

Result<Digest> Sha256::finish() {
  Digest out;
  size_t written = 0;
  if (!state_->ok || psa_hash_finish(&state_->operation, out.data(), out.size(), &written) !=
                         PSA_SUCCESS || written != out.size()) {
    return Error::CryptoFailed;
  }
  return out;
}

}  // namespace e2m

#endif
