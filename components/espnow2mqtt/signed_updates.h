#pragma once

#include "esphome/core/defines.h"

#ifdef USE_ESP32

#include <esp_partition.h>

#ifdef USE_ESPNOW2MQTT_SIGNED_UPDATES
#include "espnow2mqtt/crypto.h"
#endif

namespace esphome::espnow2mqtt {

#ifdef USE_ESPNOW2MQTT_SIGNED_UPDATES
/// From now on, the bridge starts a new firmware only if this key or another one that it trusts has signed it. That goes
/// for every way in which ESPHome writes a firmware. The keys are in update-keys.txt.
void trust_update_key(const e2m::SigningKey &key);
/// A firmware without a right signature of its own also starts others without one. This has to run before the network, so
/// that nobody can make the check fail from there, for example by using up the memory.
void check_running_firmware();
#endif

/// Why the bridge refused the last firmware, in words for the user, or nullptr if the signature was no problem
const char *signature_problem();
void clear_signature_problem();

/// Starts a firmware that ran on this bridge before, with the next restart. It can be from before the signatures, so
/// nothing checks it.
esp_err_t start_again(const esp_partition_t *partition);

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
