#include <algorithm>
#include <string>

#include "check.h"
#include "espnow2mqtt/cpace.h"

using namespace e2m;

namespace {

template <size_t N>
std::array<uint8_t, N> array_of(const char* hex) {
  std::array<uint8_t, N> out{};
  const Bytes bytes = check::hex(hex);
  std::copy_n(bytes.begin(), std::min(N, bytes.size()), out.begin());
  return out;
}

// The vectors for X25519 and SHA-512 in appendix B.1 of draft-irtf-cfrg-cpace-21.
const Bytes kPassword = check::text("Password");
const Bytes kChannel = check::hex("0b415f696e69746961746f720b425f726573706f6e646572");
const Bytes kSession = check::hex("7e4b4791d6a8ef019b936c79fb7f2c57");
const PublicKey kGenerator =
    array_of<32>("d04bf6d41f6a289632a2e929fa29bebd51092512a7829fdde7d314b62f05a73f");
const PrivateKey kFirstPrivate =
    array_of<32>("21b4f4bd9e64ed355c3eb676a28ebedaf6d8f17bdc365995b319097153044080");
const PublicKey kFirst =
    array_of<32>("1d13c89278cdadd826f6d8d7f887701430f8380ddc17611cdd6dc989ce0c9f32");
const PrivateKey kSecondPrivate =
    array_of<32>("848b0779ff415f0af4ea14df9dd1d3c29ac41d836c7808896c4eba19c51ac40a");
const PublicKey kSecond =
    array_of<32>("248cccf6d5cdc3646f0ad593f9e6cef4e69d4945f8372e623512ecea32185623");
const SharedSecret kShared =
    array_of<32>("5b067effbdc0b2a0e1d907b21ebb25cfedb96a852179a847c37e43ee71322c6b");
const LongDigest kSecret = array_of<64>(
    "6e19b875f7a561d6b3ca3dbb9ef42ac55de3e717881018204b8922b4d5e53bb2"
    "aa82c300bea7b65d2b671da71922ddf6472301b79bc270adfa8bf413285f2263");

}  // namespace

TEST(sha512_matches_fips_180) {
  const Result<LongDigest> hash = sha512(check::text("abc"));
  REQUIRE_OK(hash);
  CHECK(*hash == array_of<64>("ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
                              "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f"));
}

TEST(cpace_matches_the_vectors_of_the_draft) {
  const Result<PublicKey> generator = cpace_generator(kPassword, kChannel, kSession);
  REQUIRE_OK(generator);
  CHECK(*generator == kGenerator);
  CHECK(*shared_secret(kFirstPrivate, kGenerator) == kFirst);
  CHECK(*shared_secret(kSecondPrivate, kGenerator) == kSecond);
  CHECK(*shared_secret(kFirstPrivate, kSecond) == kShared);
  CHECK(*shared_secret(kSecondPrivate, kFirst) == kShared);

  const Bytes first_data = check::text("ADa");
  const Bytes second_data = check::text("ADb");
  const Result<CpaceResult> result =
      cpace_finish(kShared, CpaceTranscript{kSession, kFirst, first_data, kSecond, second_data});
  REQUIRE_OK(result);
  CHECK(result->secret == kSecret);
}

TEST(cpace_gives_both_sides_the_same_secret_only_with_the_same_password) {
  const PublicKey generator = *cpace_generator(kPassword, kChannel, kSession);
  const KeyPair first = *cpace_key_pair(generator);
  const KeyPair second = *cpace_key_pair(generator);
  CHECK(first.public_key != second.public_key);
  CHECK(*shared_secret(first.private_key, second.public_key) ==
        *shared_secret(second.private_key, first.public_key));

  const KeyPair guess = *cpace_key_pair(*cpace_generator(check::text("password"), kChannel, kSession));
  CHECK(*shared_secret(first.private_key, guess.public_key) !=
        *shared_secret(guess.private_key, first.public_key));
}

TEST(cpace_generator_depends_on_the_channel_and_the_session) {
  Bytes other = kChannel;
  other.back() ^= 1;
  CHECK(*cpace_generator(kPassword, other, kSession) != kGenerator);
  other = kSession;
  other.back() ^= 1;
  CHECK(*cpace_generator(kPassword, kChannel, other) != kGenerator);
  CHECK_ERROR(cpace_generator(Bytes(101, 'x'), kChannel, kSession), Error::TooLarge);
}

// With such a key, anybody would know the secret.
TEST(cpace_refuses_a_public_key_of_low_order) {
  PublicKey low{};
  CHECK_ERROR(shared_secret(kFirstPrivate, low), Error::CryptoFailed);
  low[0] = 1;
  CHECK_ERROR(shared_secret(kFirstPrivate, low), Error::CryptoFailed);
}
