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

}  // namespace e2m
