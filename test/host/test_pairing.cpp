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

TEST(both_sides_get_the_same_key_from_the_same_code) {
  const SessionId session = {7};
  const Mac device = {1, 2, 3, 4, 5, 6};
  const Mac bridge = {6, 5, 4, 3, 2, 1};
  const KeyPair of_device = *code_key_pair("204816", session, device);
  const CodePairReq request{session, of_device.public_key};
  const auto pair_with = [&](const std::string& code, const Mac& says, const Mac& hears) {
    const KeyPair of_bridge = *code_key_pair(code, session, device);
    const CodePairingResult theirs =
        *derive_code_pairing(*shared_secret(of_bridge.private_key, of_device.public_key), request,
                             of_bridge.public_key, says);
    const CodePairingResult ours =
        *derive_code_pairing(*shared_secret(of_device.private_key, of_bridge.public_key), request,
                             of_bridge.public_key, hears);
    CHECK_EQ(theirs.key.bytes == ours.key.bytes, same_confirm(theirs.confirm, ours.confirm));
    return same_confirm(theirs.confirm, ours.confirm);
  };
  CHECK(pair_with("204816", bridge, bridge));
  CHECK(!pair_with("204817", bridge, bridge));
  CHECK(!pair_with("", bridge, bridge));
  CHECK(!pair_with("204816", bridge, device));  // somebody changed the address
  CHECK_ERROR(code_key_pair(std::string(33, 'x'), session, device), Error::TooLarge);
}

TEST(payloads_with_a_code_have_a_fixed_size) {
  CodePairReq request{};
  request.session[15] = 0x5E;
  request.device[0] = 0xD0;
  Bytes encoded = encode(request);
  REQUIRE(encoded.size() == 48);
  CHECK_EQ(encoded[15], 0x5E);
  CHECK_EQ(encoded[16], 0xD0);
  const Result<CodePairReq> asked = decode_code_pair_req(encoded);
  REQUIRE_OK(asked);
  CHECK(asked->session == request.session && asked->device == request.device);
  CHECK_ERROR(decode_code_pair_req(Bytes(47)), Error::Truncated);
  CHECK_ERROR(decode_code_pair_req(Bytes(49)), Error::TrailingBytes);

  CodePairResp response{};
  response.device[0] = 0xD0;
  response.bridge[0] = 0xB0;
  response.confirm[15] = 0xC7;
  encoded = encode(response);
  REQUIRE(encoded.size() == 80);
  CHECK_EQ(encoded[32], 0xB0);
  CHECK_EQ(encoded[79], 0xC7);
  const Result<CodePairResp> answered = decode_code_pair_resp(encoded);
  REQUIRE_OK(answered);
  CHECK(answered->device == response.device && answered->bridge == response.bridge);
  CHECK(same_confirm(answered->confirm, response.confirm));
  CHECK_ERROR(decode_code_pair_resp(Bytes(79)), Error::Truncated);
  CHECK_ERROR(decode_code_pair_resp(Bytes(81)), Error::TrailingBytes);
}
