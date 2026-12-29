#pragma once

#include <cstdint>

namespace esphome::espnow2mqtt {

// NVS layout: "epoch", "given_epoch", "boots", "keys_state", "led", "led_pin" and "way_back" are u32, "antenna", "backup_key", "links" and "open_links" are blobs and "name" is a string. In the other namespace, each
// device has a blob under its MAC address: the key, then the encoded description. 64 devices with 4 KB each need 8512 entries, or 276 KB with the page that NVS keeps free.
// ESPHome's partition has 448 KB. In a third namespace, a device has a small blob while settings wait for it.
inline constexpr const char *NVS_SETTINGS = "espnow2mqtt";
inline constexpr const char *NVS_DEVICES = "e2m_devices";
inline constexpr const char *NVS_WAITING = "e2m_waiting";
// The highest epoch that a boot may have used
inline constexpr const char *NVS_EPOCH = "epoch";
// See e2m::Bridge::set_given_epoch()
inline constexpr const char *NVS_GIVEN_EPOCH = "given_epoch";
inline constexpr const char *NVS_BOOTS = "boots";
// Whose device keys are in flash. A new bridge has no value here.
inline constexpr const char *NVS_KEYS = "keys_state";
inline constexpr uint32_t KEYS_NONE = 0;
inline constexpr uint32_t KEYS_RESTORING = 1;  // a part of a backup, not to be used
inline constexpr uint32_t KEYS_OWN = 2;        // they count more than any backup, also if there are none left
inline constexpr const char *NVS_CHANNEL = "channel";  // u32, also in own_channel.cpp
inline constexpr const char *NVS_BACKUP_KEY = "backup_key";
inline constexpr const char *NVS_NAME = "name";
inline constexpr const char *NVS_LINKS = "links";
inline constexpr const char *NVS_OPEN_LINKS = "open_links";

// What the user reads if a sealed secret doesn't open, also in flash.cpp
inline constexpr const char *SEALED_ERROR =
    "The bridge can't read this secret. Ask it for a new key with seal_key, and use that key within a minute";

}  // namespace esphome::espnow2mqtt
