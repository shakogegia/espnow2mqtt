#include "espnow2mqtt/backup.h"

#include <algorithm>

#include "espnow2mqtt/base64.h"
#include "espnow2mqtt/crypto.h"

namespace e2m {
namespace {

constexpr std::string_view kBackupMark = "e2m-backup-1:";
constexpr std::string_view kHandoverMark = "e2m-move-1:";
constexpr std::string_view kOfferMark = "e2m-ready-1:";
constexpr size_t kSaltSize = 16;
constexpr size_t kMaxPlain = 4096;
constexpr uint32_t kMinEpochJump = 0x1000000;
constexpr uint32_t kRandomEpochs = 0xFFFFFF;
constexpr uint32_t kMinHandoverJump = 0x100000;
constexpr uint32_t kRandomHandoverEpochs = 0xFFFFF;
constexpr size_t kMaxHandover = 2 * 4096 + 64;

ByteView view(std::string_view s) {
  return ByteView(reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

Result<Digest> derive(const BackupKey& key, std::string_view mark, std::string_view label,
                      ByteView from) {
  Writer w(mark.size() + label.size() + 1 + from.size());
  w.bytes(view(mark));
  w.bytes(view(label));
  w.u8(0);
  w.bytes(from);
  return hmac_sha256(key, w.written());
}

// A key for this one content, so that the nonce can be zero.
Result<Key> content_key(const BackupKey& key, std::string_view mark, ByteView salt) {
  Result<Digest> digest = derive(key, mark, "key", salt);
  if (!digest) return digest.error();
  Key out;
  std::copy_n(digest->begin(), out.bytes.size(), out.bytes.begin());
  return out;
}

Result<std::string> seal_text(const BackupKey& key, std::string_view mark, ByteView plain) {
  Result<Digest> digest = derive(key, mark, "salt", plain);
  if (!digest) return digest.error();
  Bytes out(digest->begin(), digest->begin() + kSaltSize);
  Result<Key> once = content_key(key, mark, out);
  if (!once) return once.error();
  Result<Bytes> sealed = ccm_seal(*once, Nonce{}, view(mark), plain);
  if (!sealed) return sealed.error();
  out.insert(out.end(), sealed->begin(), sealed->end());
  return std::string(mark) + to_base64(out);
}

Result<Bytes> open_text(const BackupKey& key, std::string_view mark, std::string_view text) {
  if (text.substr(0, mark.size()) != mark) return Error::BadMagic;
  Result<Bytes> bytes = from_base64(text.substr(mark.size()));
  if (!bytes) return bytes.error();
  if (bytes->size() < kSaltSize + kTagSize) return Error::Truncated;
  Result<Key> once = content_key(key, mark, ByteView(*bytes).first(kSaltSize));
  if (!once) return once.error();
  return ccm_open(*once, Nonce{}, view(mark), ByteView(*bytes).skip(kSaltSize));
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

  return seal_text(key, kBackupMark, *plain);
}

Result<Backup> open_backup(const BackupKey& key, std::string_view text) {
  Result<Bytes> plain = open_text(key, kBackupMark, text);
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

Result<std::string> seal_offer(const BackupKey& key, const Offer& offer) {
  Writer w(64);
  w.bytes(offer.challenge);
  w.bytes(offer.mac);
  w.u32(offer.epoch);
  w.u32(offer.highest);
  Result<Bytes> plain = std::move(w).finish();
  return plain ? seal_text(key, kOfferMark, *plain) : plain.error();
}

Result<Offer> open_offer(const BackupKey& key, std::string_view text) {
  Result<Bytes> plain = open_text(key, kOfferMark, text);
  if (!plain) return plain.error();
  Reader r(*plain);
  Offer offer;
  offer.challenge = r.array<8>();
  offer.mac = r.array<6>();
  offer.epoch = r.u32();
  offer.highest = r.u32();
  if (Result<void> status = r.finish(); !status) return status.error();
  return offer;
}

Result<std::string> seal_handover(const BackupKey& key, const Handover& handover) {
  Writer w(kMaxHandover);
  w.bytes(handover.challenge);
  w.u32(handover.epoch);
  w.bytes(handover.mac);
  w.bytes(handover.key.bytes);
  w.u8(handover.stays_awake);
  w.u16(static_cast<uint16_t>(handover.settings.size()));
  w.bytes(handover.settings);
  w.bytes(handover.description);
  Result<Bytes> plain = std::move(w).finish();
  return plain ? seal_text(key, kHandoverMark, *plain) : plain.error();
}

Result<Handover> open_handover(const BackupKey& key, std::string_view text) {
  Result<Bytes> plain = open_text(key, kHandoverMark, text);
  if (!plain) return plain.error();
  Reader r(*plain);
  Handover handover;
  handover.challenge = r.array<8>();
  handover.epoch = r.u32();
  handover.mac = r.array<6>();
  handover.key.bytes = r.array<16>();
  handover.stays_awake = r.u8() & 1;  // the other bits are for later versions
  const ByteView settings = r.bytes(r.u16());
  handover.settings.assign(settings.begin(), settings.end());
  const ByteView description = r.rest();
  handover.description.assign(description.begin(), description.end());
  if (Result<void> status = r.finish(); !status) return status.error();
  return handover;
}

Result<uint32_t> epoch_after_handover(uint32_t highest, const Offer& offer, uint32_t random) {
  const uint32_t jump = kMinHandoverJump + (random & kRandomHandoverEpochs);
  const uint32_t above = std::max(highest, offer.highest);
  // Room for a restore of the backup after it
  if (above >= UINT32_MAX - 2 * kMinEpochJump - kRandomEpochs - jump) return Error::OutOfCounters;
  // Many devices that move one after the other need only one jump
  if (offer.epoch >= highest && offer.epoch - highest >= kMinHandoverJump) return offer.epoch;
  return above + jump;
}

}  // namespace e2m
