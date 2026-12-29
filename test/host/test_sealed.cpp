#include "check.h"
#include "espnow2mqtt/base64.h"
#include "espnow2mqtt/sealed.h"

using namespace e2m;

namespace {

ByteView view(std::string_view s) {
  return ByteView(reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

KeyPair receiver() {
  Result<KeyPair> pair = generate_key_pair();
  return pair ? *pair : KeyPair{};
}

std::string sealed_for(const KeyPair& pair, std::string_view purpose, std::string_view secret) {
  Result<std::string> sealed = seal_secret(pair.public_key, purpose, view(secret));
  return sealed ? *sealed : "";
}

}  // namespace

TEST(a_sealed_secret_opens_for_its_receiver) {
  const KeyPair pair = receiver();
  const std::string sealed = sealed_for(pair, kSealedBackupKey, "a secret");
  Result<Bytes> opened = open_secret(pair, kSealedBackupKey, sealed);
  REQUIRE_OK(opened);
  CHECK_EQ(std::string(opened->begin(), opened->end()), std::string("a secret"));
  // Nobody finds the secret in what travels
  Result<Bytes> bytes = from_base64(sealed);
  REQUIRE_OK(bytes);
  const std::string travels(bytes->begin(), bytes->end());
  CHECK(travels.find("a secret") == std::string::npos);
  // Each one has its own key
  CHECK(sealed != sealed_for(pair, kSealedBackupKey, "a secret"));
}

TEST(a_sealed_secret_opens_for_nobody_else) {
  const KeyPair pair = receiver();
  const std::string sealed = sealed_for(pair, kSealedBackupKey, "a secret");
  CHECK_ERROR(open_secret(receiver(), kSealedBackupKey, sealed), Error::AuthFailed);
  CHECK_ERROR(open_secret(pair, kSealedMqttLogin, sealed), Error::AuthFailed);
  Result<Bytes> bytes = from_base64(sealed);
  REQUIRE_OK(bytes);
  for (size_t i = 0; i < bytes->size(); ++i) {
    Bytes changed = *bytes;
    changed[i] ^= 1;
    CHECK(!open_secret(pair, kSealedBackupKey, to_base64(changed)));
  }
  CHECK_ERROR(open_secret(pair, kSealedBackupKey, "not base64!"), Error::BadValue);
  CHECK_ERROR(open_secret(pair, kSealedBackupKey, ""), Error::Truncated);
  CHECK_ERROR(open_secret(pair, kSealedBackupKey, to_base64(Bytes(39))), Error::Truncated);
  CHECK_ERROR(open_secret(pair, kSealedBackupKey, to_base64(Bytes(2000))), Error::TooLarge);
  // A public key of low order gives a key that everybody knows
  CHECK_ERROR(open_secret(pair, kSealedBackupKey, to_base64(Bytes(48))), Error::CryptoFailed);
}

TEST(a_secret_that_python_sealed) {
  // As Home Assistant does it, with the cryptography package. The private keys are 1 to 32 for
  // the receiver and 101 to 132 for the sender.
  KeyPair pair;
  for (size_t i = 0; i < pair.private_key.size(); ++i) pair.private_key[i] = uint8_t(i + 1);
  Result<PublicKey> public_key = public_key_of(pair.private_key);
  REQUIRE_OK(public_key);
  pair.public_key = *public_key;
  CHECK_EQ(Bytes(pair.public_key.begin(), pair.public_key.end()),
           check::hex("07a37cbc142093c8b755dc1b10e86cb426374ad16aa853ed0bdfc0b2b86d1c7c"));
  Result<Bytes> opened = open_secret(
      pair, kSealedMqttLogin,
      "VxR2nRFr92Q2rnS8eT0sMK0ZA8WaxSc4BcfiaYtBDDaPQ0T5sAfxKw6c4LZ2L2npvrqQGPY0pBkkq6O9AiCB9gw3ygGy"
      "YEPHrjxp66TI");
  REQUIRE_OK(opened);
  Result<MqttLoginSecret> login = read_mqtt_login(*opened);
  REQUIRE_OK(login);
  CHECK_EQ(login->host, std::string("192.0.2.7"));
  CHECK_EQ(login->port, 1883);
  CHECK_EQ(login->username, std::string("bridges"));
  CHECK_EQ(login->password, std::string("battery staple"));
}

TEST(an_mqtt_login_as_a_secret) {
  const MqttLoginSecret login{"", 1884, std::string(256, 'u'), "p\0ss"};
  Result<MqttLoginSecret> read = read_mqtt_login(write_mqtt_login(login));
  REQUIRE_OK(read);
  CHECK_EQ(read->host, login.host);
  CHECK_EQ(read->port, login.port);
  CHECK_EQ(read->username, login.username);
  CHECK_EQ(read->password, login.password);

  Bytes bytes = write_mqtt_login({"broker", 1883, "me", "secret"});
  CHECK_EQ(bytes, check::hex("5b07 0600 62726f6b6572 0200 6d65 0600 736563726574"));
  bytes.push_back(0);
  CHECK_ERROR(read_mqtt_login(bytes), Error::TrailingBytes);
  bytes.resize(bytes.size() - 3);
  CHECK_ERROR(read_mqtt_login(bytes), Error::Truncated);
  CHECK_ERROR(read_mqtt_login(Bytes{}), Error::Truncated);
}
