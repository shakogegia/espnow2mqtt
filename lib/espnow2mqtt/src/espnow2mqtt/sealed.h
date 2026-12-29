#pragma once

#include <string>
#include <string_view>

#include "espnow2mqtt/bytes.h"
#include "espnow2mqtt/crypto.h"

// A secret for the bridge that goes a way where others can read it, such as an action that
// Home Assistant runs for an integration: its arguments are in events that everything in
// Home Assistant sees.
//
// The bridge makes a key pair for one secret and gives out the public key. The sender makes a key
// pair too, and both get the same key from X25519. The secret goes back as base64 of the sender's
// public key and then the secret under AES-128-CCM, with what it is for as the extra data.
//
// Nobody proves who they are. This keeps a secret from those who only read, as an encrypted
// connection does.

namespace e2m {

// What a secret is for, so that one can't pass for another
inline constexpr std::string_view kSealedMqttLogin = "mqtt-login";
inline constexpr std::string_view kSealedBackupKey = "backup-key";

// AuthFailed if it is for another key or another purpose, or if somebody changed it.
Result<Bytes> open_secret(const KeyPair& receiver, std::string_view purpose,
                          std::string_view sealed);

// The sender's side, which Home Assistant has in Python. Here it is for the tests.
Result<std::string> seal_secret(const PublicKey& receiver, std::string_view purpose,
                                ByteView secret);

// The MQTT server and login as a secret: the port, and then the host, the user name and the
// password, each after its size in two bytes.
struct MqttLoginSecret {
  std::string host;
  uint16_t port = 0;
  std::string username;
  std::string password;
};

Bytes write_mqtt_login(const MqttLoginSecret& login);
Result<MqttLoginSecret> read_mqtt_login(ByteView secret);

}  // namespace e2m
