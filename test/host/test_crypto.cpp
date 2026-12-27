#include <algorithm>
#include <utility>

#include "check.h"
#include "espnow2mqtt/crypto.h"

using namespace e2m;

namespace {

// RFC 3610 section 8, packet vector #1: 8-byte tag, 13-byte nonce.
const Key kRfcKey = {{0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xCB,
                      0xCC, 0xCD, 0xCE, 0xCF}};
const Nonce kRfcNonce = {0x00, 0x00, 0x00, 0x03, 0x02, 0x01, 0x00,
                         0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5};
const Bytes kRfcAad = check::hex("00 01 02 03 04 05 06 07");
const Bytes kRfcPlaintext = check::hex(
    "08 09 0A 0B 0C 0D 0E 0F 10 11 12 13 14 15 16 17 18 19 1A 1B 1C 1D 1E");
const Bytes kRfcSealed = check::hex(
    "58 8C 97 9A 61 C6 63 D2 F0 66 D0 C2 C0 F9 89 80 6D 5F 6B 61 DA C3 84"
    "17 E8 D1 2C FD F9 26 E0");

}  // namespace

TEST(ccm_seal_matches_rfc3610_packet_vector_1) {
  Result<Bytes> sealed = ccm_seal(kRfcKey, kRfcNonce, kRfcAad, kRfcPlaintext);
  REQUIRE_OK(sealed);
  CHECK_EQ(*sealed, kRfcSealed);
}

TEST(ccm_open_matches_rfc3610_packet_vector_1) {
  Result<Bytes> plaintext = ccm_open(kRfcKey, kRfcNonce, kRfcAad, kRfcSealed);
  REQUIRE_OK(plaintext);
  CHECK_EQ(*plaintext, kRfcPlaintext);
}

// Long messages take another way through mbedTLS. Python's cryptography package made these.
TEST(ccm_seals_and_opens_long_messages) {
  const std::pair<size_t, const char*> examples[] = {
      {255, "abe9febf784147ec3d613e0822160d63ef8672c20b9698b118191cabd78e7dd6"},
      {256, "71b29486943e584f1aa831cede7464b677d5a0ff5e0bcee0a5b5c2502a2076a0"},
      {1000, "90740b081ddc653811f58eb144430cf55162d24028d98f6ba55ede0c77d2d29a"},
      {1010, "9fe36fabb7c61d0d0a1ae95fb186b10f2e3a7ea0eebd78be05fedb7a53b39956"},
  };
  Bytes aad(24);
  for (size_t i = 0; i < aad.size(); ++i) aad[i] = static_cast<uint8_t>(i + 1);
  for (const auto& [size, hash_of_sealed] : examples) {
    Bytes plaintext(size);
    for (size_t i = 0; i < size; ++i) plaintext[i] = static_cast<uint8_t>(i * 7);
    const Result<Bytes> sealed = ccm_seal(kRfcKey, kRfcNonce, aad, plaintext);
    REQUIRE_OK(sealed);
    Sha256 hash;
    hash.add(*sealed);
    const Digest digest = *hash.finish();
    CHECK_EQ(Bytes(digest.begin(), digest.end()), check::hex(hash_of_sealed));
    const Result<Bytes> opened = ccm_open(kRfcKey, kRfcNonce, aad, *sealed);
    REQUIRE_OK(opened);
    CHECK_EQ(*opened, plaintext);
    // One changed bit anywhere, also in each byte of the tag
    for (size_t at = 0; at < sealed->size(); at += at + kTagSize < size ? 31 : 1) {
      Bytes changed = *sealed;
      changed[at] ^= 0x80;
      CHECK_ERROR(ccm_open(kRfcKey, kRfcNonce, aad, changed), Error::AuthFailed);
    }
    Bytes other_aad = aad;
    other_aad[23] ^= 1;
    CHECK_ERROR(ccm_open(kRfcKey, kRfcNonce, other_aad, *sealed), Error::AuthFailed);
  }
}

TEST(ccm_open_rejects_a_changed_tag_or_aad) {
  Bytes bad_tag = kRfcSealed;
  bad_tag.back() ^= 0x01;
  CHECK_ERROR(ccm_open(kRfcKey, kRfcNonce, kRfcAad, bad_tag), Error::AuthFailed);

  Bytes bad_aad = kRfcAad;
  bad_aad[0] ^= 0x01;
  CHECK_ERROR(ccm_open(kRfcKey, kRfcNonce, bad_aad, kRfcSealed), Error::AuthFailed);
}

namespace {

template <size_t N>
std::array<uint8_t, N> array_of(const char* hex) {
  std::array<uint8_t, N> out{};
  Bytes bytes = check::hex(hex);
  std::copy_n(bytes.begin(), std::min(N, bytes.size()), out.begin());
  return out;
}

template <size_t N>
Bytes bytes_of(const std::array<uint8_t, N>& a) {
  return Bytes(a.begin(), a.end());
}

// RFC 7748 section 6.1.
const PrivateKey kAlicePrivate =
    array_of<32>("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
const PublicKey kAlicePublic =
    array_of<32>("8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a");
const PrivateKey kBobPrivate =
    array_of<32>("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb");
const PublicKey kBobPublic =
    array_of<32>("de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f");
const SharedSecret kShared =
    array_of<32>("4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742");

}  // namespace

TEST(x25519_matches_rfc7748_section_6_1) {
  Result<PublicKey> alice = public_key_of(kAlicePrivate);
  Result<PublicKey> bob = public_key_of(kBobPrivate);
  REQUIRE_OK(alice);
  REQUIRE_OK(bob);
  CHECK_EQ(bytes_of(*alice), bytes_of(kAlicePublic));
  CHECK_EQ(bytes_of(*bob), bytes_of(kBobPublic));

  Result<SharedSecret> from_alice = shared_secret(kAlicePrivate, kBobPublic);
  Result<SharedSecret> from_bob = shared_secret(kBobPrivate, kAlicePublic);
  REQUIRE_OK(from_alice);
  REQUIRE_OK(from_bob);
  CHECK_EQ(bytes_of(*from_alice), bytes_of(kShared));
  CHECK_EQ(bytes_of(*from_bob), bytes_of(kShared));
}

TEST(x25519_refuses_a_public_key_that_forces_the_secret) {
  // Points of low order give the shared secret 0 with every private key.
  for (const char* point :
       {"0000000000000000000000000000000000000000000000000000000000000000",
        "0100000000000000000000000000000000000000000000000000000000000000",
        "e0eb7a7c3b41b8ae1656e3faf19fc46ada098deb9c32b1fd866205165f49b800"}) {
    CHECK_ERROR(shared_secret(kAlicePrivate, array_of<32>(point)), Error::CryptoFailed);
  }
}

TEST(generated_key_pairs_agree_and_differ) {
  Result<KeyPair> a = generate_key_pair();
  Result<KeyPair> b = generate_key_pair();
  REQUIRE_OK(a);
  REQUIRE_OK(b);
  CHECK(a->public_key != b->public_key);
  Result<SharedSecret> ab = shared_secret(a->private_key, b->public_key);
  Result<SharedSecret> ba = shared_secret(b->private_key, a->public_key);
  REQUIRE_OK(ab);
  REQUIRE_OK(ba);
  CHECK_EQ(bytes_of(*ab), bytes_of(*ba));
}

// RFC 4231 test cases 1, 2 and 6 (a key longer than one SHA-256 block).
TEST(hmac_sha256_matches_rfc4231) {
  Result<Digest> one = hmac_sha256(Bytes(20, 0x0b), check::text("Hi There"));
  REQUIRE_OK(one);
  CHECK_EQ(bytes_of(*one),
           check::hex("b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"));

  Result<Digest> two = hmac_sha256(check::text("Jefe"), check::text("what do ya want for nothing?"));
  REQUIRE_OK(two);
  CHECK_EQ(bytes_of(*two),
           check::hex("5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"));

  Result<Digest> six =
      hmac_sha256(Bytes(131, 0xaa),
                  check::text("Test Using Larger Than Block-Size Key - Hash Key First"));
  REQUIRE_OK(six);
  CHECK_EQ(bytes_of(*six),
           check::hex("60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"));
}

TEST(x25519_refuses_public_keys_that_make_the_secret_zero) {
  const KeyPair own = *generate_key_pair();
  const char* low_order[] = {
      "0000000000000000000000000000000000000000000000000000000000000000",
      "0100000000000000000000000000000000000000000000000000000000000000",
      "e0eb7a7c3b41b8ae1656e3faf19fc46ada098deb9c32b1fd866205165f49b800",
      "5f9c95bca3508c24b1d0b1559c83ef5b04445cc4581c8e86d8224eddd09f1157",
      "ecffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f",
  };
  for (const char* text : low_order) {
    PublicKey other{};
    const Bytes bytes = check::hex(text);
    std::copy(bytes.begin(), bytes.end(), other.begin());
    CHECK_ERROR(shared_secret(own.private_key, other), Error::CryptoFailed);
  }
}

// RFC 6979, A.2.5, with SHA-256 and the message "sample".
TEST(a_signature_with_p256_is_checked) {
  const SigningKey key = array_of<65>(
      "0460fed4ba255a9d31c961eb74c6356d68c049b8923b61fa6ce669622e60f29fb6"
      "7903fe1008b8bc99a41ae9e95628bc64f2f1b20c2d7e9f5177a3c294d4462299");
  const Signature signature = array_of<64>(
      "efd48b2aacb6a8fd1140dd9cd45e81d69d2c877b56aaf991c34d0ea84eaf3716"
      "f7cb1c942d657c41d436c7a1b6e29f65f3e900dbb9aff4064dc4ab2f843acda8");
  CHECK(verify(key, check::text("sample"), signature).ok());
  CHECK_ERROR(verify(key, check::text("Sample"), signature), Error::AuthFailed);

  Signature changed = signature;
  changed[63] ^= 1;
  CHECK_ERROR(verify(key, check::text("sample"), changed), Error::AuthFailed);
  CHECK_ERROR(verify(key, check::text("sample"), Signature{}), Error::AuthFailed);
  SigningKey other = key;
  other[64] ^= 1;  // not on the curve
  CHECK(!verify(other, check::text("sample"), signature).ok());
}

TEST(sha256_of_pieces) {
  Sha256 hash;
  hash.add(check::text("a"));
  hash.add(Bytes());
  Sha256 moved = std::move(hash);
  moved.add(check::text("bc"));
  const Result<Digest> digest = moved.finish();
  REQUIRE_OK(digest);
  CHECK_EQ(bytes_of(*digest),
           check::hex("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
}
