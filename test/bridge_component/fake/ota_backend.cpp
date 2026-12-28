// ESPHome's part of an update. In a file of its own, because the linker replaces a function that it calls.

#include "platform.h"

#include <mbedtls/md5.h>

namespace esphome {

namespace ota {

std::string md5_of(const std::string &data) {
  uint8_t digest[16];
  mbedtls_md5(reinterpret_cast<const uint8_t *>(data.data()), data.size(), digest);
  std::string hex;
  for (const uint8_t byte : digest) {
    char digits[3];
    snprintf(digits, sizeof digits, "%02x", byte);
    hex += digits;
  }
  return hex;
}

OTAResponseTypes OTABackend::write(uint8_t *data, size_t size) {
  this->written_.append(reinterpret_cast<const char *>(data), size);
  return this->written_.starts_with("firmware ") ? OTA_RESPONSE_OK : OTA_RESPONSE_ERROR_MAGIC;
}

OTAResponseTypes OTABackend::end() {
  if (this->md5_ != md5_of(this->written_))
    return OTA_RESPONSE_ERROR_MD5_MISMATCH;
  const auto *other = esp_partition_find_first(
      ESP_PARTITION_TYPE_APP, chip.app == 0x10 ? ESP_PARTITION_SUBTYPE_APP_OTA_1 : ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr);
  chip.apps[other->subtype] = this->written_;
  if (esp_ota_set_boot_partition(other) != ESP_OK)
    return OTA_RESPONSE_ERROR_UPDATE_END;
  chip.new_firmware = this->written_;
  return OTA_RESPONSE_OK;
}

}  // namespace ota

}  // namespace esphome
