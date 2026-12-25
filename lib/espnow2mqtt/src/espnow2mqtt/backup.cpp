#include "espnow2mqtt/backup.h"

#include <algorithm>

#include "espnow2mqtt/base64.h"
#include "espnow2mqtt/crypto.h"

namespace e2m {
namespace {

constexpr std::string_view kMark = "e2m-backup-1:";
constexpr size_t kSaltSize = 16;
constexpr size_t kMaxPlain = 4096;
constexpr uint32_t kMinEpochJump = 0x1000000;
constexpr uint32_t kRandomEpochs = 0xFFFFFF;

ByteView view(std::string_view s) {
  return ByteView(reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

Result<Digest> derive(const BackupKey& key, std::string_view label, ByteView from) {
  Writer w(kMark.size() + label.size() + 1 + from.size());
  w.bytes(view(kMark));
  w.bytes(view(label));
  w.u8(0);
  w.bytes(from);
  return hmac_sha256(key, w.written());
}

// A key for this one content, so that the nonce can be zero.
Result<Key> content_key(const BackupKey& key, ByteView salt) {
  Result<Digest> digest = derive(key, "key", salt);
  if (!digest) return digest.error();
  Key out;
  std::copy_n(digest->begin(), out.bytes.size(), out.bytes.begin());
  return out;
}

}  // namespace

Result<BackupKey> parse_backup_key(std::string_view base64) {
  Result<Bytes> bytes = from_base64(base64);
  if (!bytes) return bytes.error();
  BackupKey key;
  if (bytes->size() != key.size()) return Error::BadValue;
  std::copy(bytes->begin(), bytes->end(), key.begin());
  return key;
}

Result<std::string> seal_backup(const BackupKey& key, const Backup& backup) {
  if (backup.devices.size() > 255) return Error::TooLarge;
  Writer w(kMaxPlain + 256);
  w.bytes(backup.bridge);
  w.u32(backup.epoch);
  w.u8(static_cast<uint8_t>(backup.devices.size()));
  for (const Backup::Device& device : backup.devices) {
    w.bytes(device.mac);
    w.bytes(device.key.bytes);
  }
  Result<Bytes> plain = std::move(w).finish();
  if (!plain) return plain.error();

  Result<Digest> digest = derive(key, "salt", *plain);
  if (!digest) return digest.error();
  Bytes out(digest->begin(), digest->begin() + kSaltSize);
  Result<Key> once = content_key(key, out);
  if (!once) return once.error();
  Result<Bytes> sealed = ccm_seal(*once, Nonce{}, view(kMark), *plain);
  if (!sealed) return sealed.error();
  out.insert(out.end(), sealed->begin(), sealed->end());
  return std::string(kMark) + to_base64(out);
}

Result<Backup> open_backup(const BackupKey& key, std::string_view text) {
  if (text.substr(0, kMark.size()) != kMark) return Error::BadMagic;
  Result<Bytes> bytes = from_base64(text.substr(kMark.size()));
  if (!bytes) return bytes.error();
  if (bytes->size() < kSaltSize + kTagSize) return Error::Truncated;
  const ByteView salt = ByteView(*bytes).first(kSaltSize);
  Result<Key> once = content_key(key, salt);
  if (!once) return once.error();
  Result<Bytes> plain = ccm_open(*once, Nonce{}, view(kMark), ByteView(*bytes).skip(kSaltSize));
  if (!plain) return plain.error();

  Reader r(*plain);
  Backup backup;
  backup.bridge = r.array<6>();
  backup.epoch = r.u32();
  const uint8_t count = r.u8();
  for (uint8_t i = 0; i < count && !r.failed(); ++i) {
    Backup::Device device;
    device.mac = r.array<6>();
    device.key.bytes = r.array<16>();
    backup.devices.push_back(device);
  }
  if (Result<void> status = r.finish(); !status) return status.error();
  return backup;
}

Result<uint32_t> epoch_after_restore(uint32_t in_backup, uint32_t own, uint32_t random) {
  const uint32_t highest = std::max(in_backup, own);
  const uint32_t jump = kMinEpochJump + (random & kRandomEpochs);
  // The next boot adds 1.
  if (highest >= UINT32_MAX - 1 - jump) return Error::OutOfCounters;
  return highest + jump;
}

}  // namespace e2m
