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

TEST(ccm_open_rejects_a_changed_tag_or_aad) {
  Bytes bad_tag = kRfcSealed;
  bad_tag.back() ^= 0x01;
  CHECK_ERROR(ccm_open(kRfcKey, kRfcNonce, kRfcAad, bad_tag), Error::AuthFailed);

  Bytes bad_aad = kRfcAad;
  bad_aad[0] ^= 0x01;
  CHECK_ERROR(ccm_open(kRfcKey, kRfcNonce, bad_aad, kRfcSealed), Error::AuthFailed);
}
