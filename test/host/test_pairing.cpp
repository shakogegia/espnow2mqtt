#include "check.h"
#include "espnow2mqtt/pairing.h"

using namespace e2m;

namespace {

PairingTranscript transcript() {
  PairingTranscript t{};
  t.device_key[0] = 1;
  t.bridge_key[0] = 2;
  t.device = {1, 2, 3, 4, 5, 6};
  t.bridge = {6, 5, 4, 3, 2, 1};
  t.code = "1234";
  return t;
}

}  // namespace

TEST(pairing_result_depends_on_everything_both_sides_agree_on) {
  const SharedSecret shared = {42};
  Result<PairingResult> original = derive_pairing(shared, transcript());
  REQUIRE_OK(original);

  std::vector<PairingTranscript> changed(6, transcript());
  changed[0].device_key[31] ^= 1;
  changed[1].bridge_key[31] ^= 1;
  changed[2].device[5] ^= 1;
  changed[3].bridge[5] ^= 1;
  changed[4].code = "1235";
  changed[5].code = "";
  for (const PairingTranscript& t : changed) {
    Result<PairingResult> other = derive_pairing(shared, t);
    REQUIRE_OK(other);
    CHECK(other->key.bytes != original->key.bytes);
    CHECK(!same_confirm(other->confirm, original->confirm));
  }

  Result<PairingResult> other_secret = derive_pairing(SharedSecret{43}, transcript());
  REQUIRE_OK(other_secret);
  CHECK(other_secret->key.bytes != original->key.bytes);
  CHECK(!same_confirm(other_secret->confirm, original->confirm));
}

TEST(pairing_code_is_limited_to_32_bytes) {
  PairingTranscript t = transcript();
  t.code = std::string(32, 'x');
  CHECK(derive_pairing(SharedSecret{}, t).ok());
  t.code = std::string(33, 'x');
  CHECK_ERROR(derive_pairing(SharedSecret{}, t), Error::TooLarge);
}

TEST(pairing_payloads_have_a_fixed_size) {
  PairResp response{};
  response.device[0] = 0xD0;
  response.bridge[0] = 0xB0;
  response.confirm[7] = 0xC7;
  Bytes encoded = encode(response);
  REQUIRE(encoded.size() == 72);
  CHECK_EQ(encoded[0], 0xD0);
  CHECK_EQ(encoded[32], 0xB0);
  CHECK_EQ(encoded[71], 0xC7);
  Result<PairResp> decoded = decode_pair_resp(encoded);
  REQUIRE_OK(decoded);
  CHECK(decoded->device == response.device);
  CHECK(decoded->bridge == response.bridge);
  CHECK(same_confirm(decoded->confirm, response.confirm));

  CHECK_ERROR(decode_pair_resp(ByteView(encoded).first(71)), Error::Truncated);
  CHECK(decode_pair_req(Bytes(32, 1)).ok());
  CHECK_ERROR(decode_pair_req(Bytes(31, 1)), Error::Truncated);
  CHECK_ERROR(decode_pair_req(Bytes(33, 1)), Error::TrailingBytes);
}
