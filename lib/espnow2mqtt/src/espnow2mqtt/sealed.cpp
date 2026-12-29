#include "espnow2mqtt/sealed.h"

#include <algorithm>

#include "espnow2mqtt/base64.h"

namespace e2m {
namespace {

constexpr std::string_view kMark = "e2m-sealed-1:";
constexpr size_t kMaxSecret = 1024;

ByteView view(std::string_view s) {
  return ByteView(reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

// A key for this one secret, so that the nonce can be zero.
Result<Key> secret_key(const SharedSecret& shared, const PublicKey& receiver,
                       const PublicKey& sender) {
  Writer w(kMark.size() + receiver.size() + sender.size());
  w.bytes(view(kMark));
  w.bytes(receiver);
  w.bytes(sender);
  Result<Digest> digest = hmac_sha256(shared, w.written());
  if (!digest) return digest.error();
  Key key;
  std::copy_n(digest->begin(), key.bytes.size(), key.bytes.begin());
  return key;
}

Bytes extra_data(std::string_view purpose) {
  Bytes out(kMark.begin(), kMark.end());
  out.insert(out.end(), purpose.begin(), purpose.end());
  return out;
}

}  // namespace

Result<Bytes> open_secret(const KeyPair& receiver, std::string_view purpose,
                          std::string_view sealed) {
  Result<Bytes> bytes = from_base64(sealed);
  if (!bytes) return bytes.error();
  PublicKey sender;
  if (bytes->size() < sender.size() + kTagSize) return Error::Truncated;
  if (bytes->size() > sender.size() + kMaxSecret + kTagSize) return Error::TooLarge;
  std::copy_n(bytes->begin(), sender.size(), sender.begin());
  Result<SharedSecret> shared = shared_secret(receiver.private_key, sender);
  if (!shared) return shared.error();
  Result<Key> key = secret_key(*shared, receiver.public_key, sender);
  if (!key) return key.error();
  return ccm_open(*key, Nonce{}, extra_data(purpose), ByteView(*bytes).skip(sender.size()));
}

Result<std::string> seal_secret(const PublicKey& receiver, std::string_view purpose,
                                ByteView secret) {
  if (secret.size() > kMaxSecret) return Error::TooLarge;
  Result<KeyPair> sender = generate_key_pair();
  if (!sender) return sender.error();
  Result<SharedSecret> shared = shared_secret(sender->private_key, receiver);
  if (!shared) return shared.error();
  Result<Key> key = secret_key(*shared, receiver, sender->public_key);
  if (!key) return key.error();
  Result<Bytes> sealed = ccm_seal(*key, Nonce{}, extra_data(purpose), secret);
  if (!sealed) return sealed.error();
  Bytes out(sender->public_key.begin(), sender->public_key.end());
  out.insert(out.end(), sealed->begin(), sealed->end());
  return to_base64(out);
}

Bytes write_mqtt_login(const MqttLoginSecret& login) {
  Bytes out;
  const auto u16 = [&out](size_t value) {
    out.push_back(static_cast<uint8_t>(value));
    out.push_back(static_cast<uint8_t>(value >> 8));
  };
  u16(login.port);
  for (const std::string* text : {&login.host, &login.username, &login.password}) {
    u16(text->size());
    out.insert(out.end(), text->begin(), text->end());
  }
  return out;
}

Result<MqttLoginSecret> read_mqtt_login(ByteView secret) {
  Reader r(secret);
  MqttLoginSecret login;
  login.port = r.u16();
  for (std::string* text : {&login.host, &login.username, &login.password}) {
    const ByteView bytes = r.bytes(r.u16());
    text->assign(bytes.begin(), bytes.end());
  }
  if (r.failed()) return Error::Truncated;
  if (!r.at_end()) return Error::TrailingBytes;
  return login;
}

}  // namespace e2m
