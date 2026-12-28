#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "espnow2mqtt/bytes.h"
#include "espnow2mqtt/protocol.h"

namespace e2m {

// Encrypts the backup. Its owner keeps it outside the bridge. It must be
// random, because everybody who can read the broker can try to guess it.
using BackupKey = std::array<uint8_t, 32>;

// The key as base64. BadValue if it is anything but 32 bytes.
Result<BackupKey> parse_backup_key(std::string_view base64);

// What a new bridge needs to take the place of a dead one. The descriptions are
// not in it, because each device sends its own again.
struct Backup {
  struct Device {
    Mac mac;
    Key key;
  };

  Mac bridge{};
  uint32_t epoch = 0;
  std::vector<Device> devices;
};

// Printable text. The same backup always gives the same text, so sealing it
// needs no random numbers and can't repeat a nonce for two contents.
Result<std::string> seal_backup(const BackupKey& key, const Backup& backup);

// Fails with AuthFailed for another key and for a text that somebody changed.
Result<Backup> open_backup(const BackupKey& key, std::string_view text);

// The epoch to save before a bridge uses the keys of a backup. The old bridge
// may have rebooted since it made the backup, and two bridges can restore the
// same one. Both would repeat nonces. The distance and the random part prevent
// that. Fails with OutOfCounters when the epochs are used up.
Result<uint32_t> epoch_after_restore(uint32_t in_backup, uint32_t own, uint32_t random);

// A new one for each device that a bridge takes over, so that nobody can use an old
// Handover again.
using Challenge = std::array<uint8_t, 8>;

// What a bridge says that is ready to take a device.
struct Offer {
  Challenge challenge{};
  Mac mac{};
  uint32_t epoch = 0;    // that it uses now
  uint32_t highest = 0;  // that it may use, or that another bridge may have for one of its keys
};

// What a bridge gives to another one for a device that moves there.
struct Handover {
  Challenge challenge{};  // of the bridge that gets it
  uint32_t epoch = 0;     // the lowest that the new bridge may use for the device
  Mac mac{};
  Key key;
  bool stays_awake = false;
  Bytes settings;     // that wait for the device
  Bytes description;  // empty if the device has not described itself
};

// Encrypted like a backup, but none of the three can be taken for another one.
Result<std::string> seal_offer(const BackupKey& key, const Offer& offer);
Result<Offer> open_offer(const BackupKey& key, std::string_view text);
Result<std::string> seal_handover(const BackupKey& key, const Handover& handover);
Result<Handover> open_handover(const BackupKey& key, std::string_view text);

// The epoch with which a bridge begins to use the key of a device that moved to it. The old
// bridge goes on with the key if it doesn't hear that the move worked, and can then give it to
// a third one. So each one keeps a distance to all that may have had the key before, which they
// can't close before they hear of it. `highest` is the highest epoch of those that the old
// bridge knows. Each move back and forth needs that much, so it is shorter than after a restore.
// Fails with OutOfCounters when the epochs are used up.
Result<uint32_t> epoch_after_handover(uint32_t highest, const Offer& offer, uint32_t random);

}  // namespace e2m
