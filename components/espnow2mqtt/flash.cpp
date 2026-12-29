// What the bridge keeps in flash, and its backup. These are methods of Espnow2MqttComponent.
#include "espnow2mqtt.h"

#ifdef USE_ESP32

#include <algorithm>

#include "esphome/core/application.h"
#include "esphome/core/log.h"

#include "espnow2mqtt/sealed.h"
#include "flash_names.h"

namespace esphome::espnow2mqtt {

static const char *const TAG = "espnow2mqtt";

static constexpr size_t NVS_ENTRY_SIZE = 32;
// Left for the next epochs and for ESPHome, because a bridge that can't save its epoch is dead
static constexpr size_t NVS_SPARE_ENTRIES = 64;

// Flash

esp_err_t Espnow2MqttComponent::open_flash_() {
  esp_err_t err = nvs_open(NVS_SETTINGS, NVS_READWRITE, &this->settings_);
  if (err == ESP_OK)
    err = nvs_open(NVS_DEVICES, NVS_READWRITE, &this->devices_);
  if (err == ESP_OK)
    err = nvs_open(NVS_WAITING, NVS_READWRITE, &this->waiting_);
  if (err != ESP_OK)
    return err;

  err = nvs_get_u32(this->settings_, NVS_EPOCH, &this->epoch_);
  if (err == ESP_ERR_NVS_NOT_FOUND) {
    // An earlier boot may have used the same epoch with these keys
    if (!this->saved_devices_().empty()) {
      ESP_LOGE(TAG, "The epoch is lost, so the keys are not safe any more. Without a backup, pair every device again");
      this->keys_lost_ = true;
    }
    err = this->erase_devices_();
    if (err == ESP_OK)
      err = this->save_setting_(NVS_KEYS, KEYS_NONE);
  } else if (err == ESP_OK) {
    err = nvs_get_u32(this->settings_, NVS_KEYS, &this->keys_);
    if (err == ESP_ERR_NVS_NOT_FOUND)
      err = ESP_OK;
    // The power failed during a restore, which starts over
    if (err == ESP_OK && this->keys_ == KEYS_RESTORING)
      err = this->erase_devices_();
  }
  this->reserved_epoch_ = this->epoch_ + e2m::kEpochBlock;
  if (err == ESP_OK)
    err = this->save_setting_(NVS_EPOCH, this->reserved_epoch_);
  if (err != ESP_OK)
    return err;
  // Earlier versions had one epoch per boot, and no other count
  if (nvs_get_u32(this->settings_, NVS_BOOTS, &this->boots_) != ESP_OK)
    this->boots_ = this->epoch_;
  this->boots_++;
  this->save_setting_(NVS_BOOTS, this->boots_);  // without it, only the count is wrong
  this->epoch_++;
  // The first pairing of an earlier version, or a power cut right after it
  if (this->keys_ == KEYS_NONE && !this->saved_devices_().empty())
    err = this->save_setting_(NVS_KEYS, this->keys_ = KEYS_OWN);
  return err;
}

esp_err_t Espnow2MqttComponent::save_setting_(const char *name, uint32_t value) {
  esp_err_t err = nvs_set_u32(this->settings_, name, value);
  return err == ESP_OK ? nvs_commit(this->settings_) : err;
}

esp_err_t Espnow2MqttComponent::erase_devices_() {
  esp_err_t err = nvs_erase_all(this->waiting_);
  if (err == ESP_OK)
    err = nvs_commit(this->waiting_);
  if (err == ESP_OK)
    err = nvs_erase_all(this->devices_);
  return err == ESP_OK ? nvs_commit(this->devices_) : err;
}

std::vector<e2m::Mac> Espnow2MqttComponent::saved_devices_() {
  std::vector<e2m::Mac> macs;
  nvs_iterator_t it = nullptr;
  esp_err_t err = nvs_entry_find_in_handle(this->devices_, NVS_TYPE_BLOB, &it);
  while (err == ESP_OK) {
    nvs_entry_info_t info;
    nvs_entry_info(it, &info);
    e2m::Mac mac;
    if (parse_hex(info.key, mac.data(), mac.size()))
      macs.push_back(mac);
    err = nvs_entry_next(&it);
  }
  nvs_release_iterator(it);
  return macs;
}

std::optional<e2m::SavedDevice> Espnow2MqttComponent::load_device_(const e2m::Mac &mac) {
  const std::string name = e2m::mac_text(mac);
  e2m::SavedDevice saved;
  size_t size = 0;
  esp_err_t err = nvs_get_blob(this->devices_, name.c_str(), nullptr, &size);
  if (err == ESP_ERR_NVS_NOT_FOUND)
    return std::nullopt;
  e2m::Bytes blob(size);
  if (err == ESP_OK)
    err = nvs_get_blob(this->devices_, name.c_str(), blob.data(), &size);
  if (err == ESP_OK && size < saved.key.bytes.size())
    err = ESP_ERR_NVS_INVALID_LENGTH;
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Can't read %s from flash: %s", name.c_str(), esp_err_to_name(err));
    return std::nullopt;
  }
  const auto description = blob.begin() + saved.key.bytes.size();
  std::copy(blob.begin(), description, saved.key.bytes.begin());
  saved.description.assign(description, blob.end());
  return saved;
}

esp_err_t Espnow2MqttComponent::check_room_(size_t blob_size) {
  nvs_stats_t stats;
  esp_err_t err = nvs_get_stats(nullptr, &stats);
  if (err == ESP_OK && stats.available_entries < blob_size / NVS_ENTRY_SIZE + NVS_SPARE_ENTRIES)
    err = ESP_ERR_NVS_NOT_ENOUGH_SPACE;
  return err;
}

bool Espnow2MqttComponent::save_device_(const e2m::DeviceRecord &record) {
  const std::string name = e2m::mac_text(record.mac);
  const auto &key = record.saved.key.bytes;
  e2m::Bytes blob(key.begin(), key.end());
  blob.insert(blob.end(), record.saved.description.begin(), record.saved.description.end());

  esp_err_t err = this->check_room_(blob.size());
  if (err == ESP_OK)
    err = nvs_set_blob(this->devices_, name.c_str(), blob.data(), blob.size());
  if (err == ESP_OK)
    err = nvs_commit(this->devices_);
  // After the device, because a bridge that owns no keys would overwrite the backup with nothing
  if (err == ESP_OK && this->keys_ != KEYS_OWN)
    err = this->save_setting_(NVS_KEYS, this->keys_ = KEYS_OWN);
  if (err == ESP_OK)
    return true;

  ESP_LOGE(TAG, "Can't save %s: %s", name.c_str(), esp_err_to_name(err));
  // A lost description costs nothing, because the bridge asks the device for it after the next boot. But the device
  // must not hear that its new key works while the flash has another one. Only a restart takes the key back.
  const auto in_flash = this->load_device_(record.mac);
  if (!in_flash || in_flash->key.bytes != key)
    App.safe_reboot();
  return false;
}

void Espnow2MqttComponent::erase_device_(const e2m::Mac &mac) {
  this->save_settings_({mac, {}});
  const std::string name = e2m::mac_text(mac);
  esp_err_t err = nvs_erase_key(this->devices_, name.c_str());
  if (err == ESP_OK)
    err = nvs_commit(this->devices_);
  if (err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND)
    return;
  // Home Assistant must not show a device as gone that comes back at the next boot
  ESP_LOGE(TAG, "Can't erase %s: %s", name.c_str(), esp_err_to_name(err));
  App.safe_reboot();
}

e2m::Bytes Espnow2MqttComponent::load_settings_(const e2m::Mac &mac) {
  const std::string name = e2m::mac_text(mac);
  size_t size = 0;
  if (nvs_get_blob(this->waiting_, name.c_str(), nullptr, &size) != ESP_OK)
    return {};
  e2m::Bytes settings(size);
  if (nvs_get_blob(this->waiting_, name.c_str(), settings.data(), &size) != ESP_OK)
    return {};
  return settings;
}

void Espnow2MqttComponent::save_settings_(const e2m::SettingsRecord &record) {
  const std::string name = e2m::mac_text(record.mac);
  esp_err_t err = ESP_OK;
  if (!record.settings.empty()) {
    err = this->check_room_(record.settings.size());
    if (err == ESP_OK)
      err = nvs_set_blob(this->waiting_, name.c_str(), record.settings.data(), record.settings.size());
    if (err != ESP_OK)
      ESP_LOGW(TAG, "Can't save the settings for %s, a restart would lose them: %s", name.c_str(), esp_err_to_name(err));
  }
  // An older setting must not come back after a restart
  if (record.settings.empty() || err != ESP_OK)
    err = nvs_erase_key(this->waiting_, name.c_str());
  if (err == ESP_OK)
    err = nvs_commit(this->waiting_);
  if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND)
    ESP_LOGE(TAG, "Can't erase the old settings for %s: %s", name.c_str(), esp_err_to_name(err));
}

void Espnow2MqttComponent::load_links_() {
  auto load = [this](const char *key) -> std::string {
    size_t size = 0;
    if (nvs_get_blob(this->settings_, key, nullptr, &size) != ESP_OK)
      return "";
    std::string text(size, '\0');
    return nvs_get_blob(this->settings_, key, text.data(), &size) == ESP_OK ? text : "";
  };
  this->bridge_->restore_links(load(NVS_LINKS), load(NVS_OPEN_LINKS));
}

void Espnow2MqttComponent::save_links_(const char *key, const std::string &links) {
  esp_err_t err = this->check_room_(links.size());
  if (err == ESP_OK)
    err = nvs_set_blob(this->settings_, key, links.data(), links.size());
  // Without the new list, an old one must not come back while MQTT is away
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Can't save the links, a restart forgets them until MQTT is back: %s", esp_err_to_name(err));
    nvs_erase_key(this->settings_, key);
  }
  nvs_commit(this->settings_);
}

// Backup

void Espnow2MqttComponent::load_backup_key_() {
  if (this->config_backup_key_ != nullptr) {
    if (auto key = e2m::parse_backup_key(this->config_backup_key_))
      this->backup_key_ = *key;
    return;
  }
  e2m::BackupKey key;
  size_t size = key.size();
  if (nvs_get_blob(this->settings_, NVS_BACKUP_KEY, key.data(), &size) == ESP_OK && size == key.size())
    this->backup_key_ = key;
}

bool Espnow2MqttComponent::set_backup_key(const std::string &base64) {
  return this->set_backup_key_(base64, this->connection_->is_private());
}

bool Espnow2MqttComponent::set_backup_key_sealed(const std::string &sealed) {
  const auto secret = this->open_sealed_(e2m::kSealedBackupKey, sealed);
  if (!secret) {
    this->backup_key_error_ = SEALED_ERROR;
    return false;
  }
  return this->set_backup_key_({secret->begin(), secret->end()}, true);
}

bool Espnow2MqttComponent::set_backup_key_(const std::string &base64, bool is_private) {
  const auto key = e2m::parse_backup_key(base64);
  this->backup_key_error_.clear();
  if (!is_private) {
    this->backup_key_error_ = "The connection to the bridge is not encrypted, so the backup key would not be safe";
  } else if (this->config_backup_key_ != nullptr) {
    this->backup_key_error_ = "The backup key is in the bridge's YAML, so change it there";
  } else if (!key) {
    this->backup_key_error_ = "The backup key must be 32 bytes in base64";
  } else if (!this->bridge_) {
    this->backup_key_error_ = "The bridge could not start. Its log says why";
  }
  if (!this->backup_key_error_.empty())
    return false;
  if (this->backup_key_ == *key)
    return true;
  esp_err_t err = nvs_set_blob(this->settings_, NVS_BACKUP_KEY, key->data(), key->size());
  if (err == ESP_OK)
    err = nvs_commit(this->settings_);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Can't save the backup key: %s", esp_err_to_name(err));
    this->backup_key_error_ = "The bridge can't write to its flash";
    return false;
  }
  this->backup_key_ = *key;
  this->carry_out_(this->bridge_->enable_backup(*key, this->keys_ != KEYS_OWN));
  return true;
}

// Each step is safe to stop after, because the bridge erases the devices at its next boot until the last one is done.
bool Espnow2MqttComponent::restore_(const e2m::Backup &backup) {
  const auto epoch = e2m::epoch_after_restore(backup.epoch, this->reserved_epoch_, random_uint32());
  esp_err_t err = epoch ? this->save_setting_(NVS_KEYS, this->keys_ = KEYS_RESTORING) : ESP_ERR_INVALID_STATE;
  if (err == ESP_OK)
    err = this->erase_devices_();
  if (err == ESP_OK)
    err = this->save_setting_(NVS_EPOCH, *epoch);
  for (const auto &device : backup.devices) {
    if (err != ESP_OK)
      break;
    const auto &key = device.key.bytes;
    err = nvs_set_blob(this->devices_, e2m::mac_text(device.mac).c_str(), key.data(), key.size());
  }
  if (err == ESP_OK)
    err = nvs_commit(this->devices_);
  if (err == ESP_OK)
    err = this->save_setting_(NVS_KEYS, KEYS_OWN);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Can't restore the backup: %s", esp_err_to_name(err));
    this->erase_devices_();
    return false;
  }
  ESP_LOGW(TAG, "Restored %zu devices from the backup, restarting", backup.devices.size());
  return true;
}

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
