#include "usb_update.h"

#if defined(USE_ESP32) && defined(USE_ESPNOW2MQTT_USB) && defined(USE_OTA)

#include "esphome/core/application.h"
#include "esphome/core/log.h"

#include "../signed_updates.h"

namespace esphome::espnow2mqtt {

static const char *const TAG = "espnow2mqtt.ota";

static constexpr size_t MD5_DIGITS = 32;

// Until the answer is out
static constexpr uint32_t RESTART_DELAY_MS = 500;

static const char *reason(ota::OTAResponseTypes error) {
  if (const char *problem = signature_problem(); problem != nullptr)
    return problem;
  switch (error) {
    case ota::OTA_RESPONSE_ERROR_MAGIC:
    case ota::OTA_RESPONSE_ERROR_UPDATE_END:
      return "This is no firmware for this chip";
    case ota::OTA_RESPONSE_ERROR_WRITING_FLASH:
      return "The bridge can't write to its flash";
    case ota::OTA_RESPONSE_ERROR_ESP32_NOT_ENOUGH_SPACE:
      return "The firmware is too big for the bridge";
    case ota::OTA_RESPONSE_ERROR_MD5_MISMATCH:
      return "The firmware arrived damaged";
    case ota::OTA_RESPONSE_ERROR_UPDATE_BUSY:
      return "The bridge already installs an update";
    default:
      return "The bridge can't install the update";
  }
}

void UsbUpdate::dump_config() { ESP_LOGCONFIG(TAG, "Updates over USB: %s", this->manifest_); }

std::string UsbUpdate::start(uint32_t size, const std::string &md5) {
  this->stop();  // the computer may have lost an earlier try
  clear_signature_problem();
  if (size == 0 || md5.size() != MD5_DIGITS)
    return reason(ota::OTA_RESPONSE_ERROR_UNKNOWN);
  this->backend_ = ota::make_ota_backend();
  if (const auto error = this->backend_->begin(size); error != ota::OTA_RESPONSE_OK)
    return this->fail_(error);
  this->backend_->set_update_md5(md5.c_str());
  this->size_ = size;
  this->written_ = 0;
  ESP_LOGI(TAG, "An update with %u bytes begins", static_cast<unsigned>(size));
  this->notify_(ota::OTA_STARTED);
  return "";
}

std::string UsbUpdate::write(uint32_t offset, e2m::ByteView data) {
  if (this->backend_ == nullptr || offset != this->written_ || data.size() > this->size_ - this->written_)
    return this->fail_(ota::OTA_RESPONSE_ERROR_UNKNOWN);
  // ESPHome's function doesn't change the data, but its parameter isn't const
  const auto error = this->backend_->write(const_cast<uint8_t *>(data.data()), data.size());
  if (error != ota::OTA_RESPONSE_OK)
    return this->fail_(error);
  this->written_ += data.size();
  this->notify_(ota::OTA_IN_PROGRESS);
  return "";
}

std::string UsbUpdate::finish() {
  if (this->backend_ == nullptr || this->written_ != this->size_)
    return this->fail_(ota::OTA_RESPONSE_ERROR_UNKNOWN);
  if (const auto error = this->backend_->end(); error != ota::OTA_RESPONSE_OK)
    return this->fail_(error);
  this->backend_.reset();
  ESP_LOGI(TAG, "The update is complete. The bridge restarts with it");
  this->notify_(ota::OTA_COMPLETED);
  this->set_timeout(RESTART_DELAY_MS, [] { App.safe_reboot(); });
  return "";
}

void UsbUpdate::stop() {
  if (this->backend_ == nullptr)
    return;
  ESP_LOGW(TAG, "The update ended after %u of %u bytes", static_cast<unsigned>(this->written_),
           static_cast<unsigned>(this->size_));
  this->backend_->abort();
  this->backend_.reset();
  this->notify_(ota::OTA_ABORT);
}

std::string UsbUpdate::fail_(ota::OTAResponseTypes error) {
  ESP_LOGE(TAG, "The update failed: %s (0x%02X)", reason(error), error);
  if (this->backend_ != nullptr)
    this->backend_->abort();
  this->backend_.reset();
  this->notify_(ota::OTA_ERROR, error);
  return reason(error);
}

void UsbUpdate::notify_(ota::OTAState state, uint8_t error) {
#ifdef USE_OTA_STATE_LISTENER
  this->notify_state_(state, this->size_ == 0 ? 0.0f : 100.0f * this->written_ / this->size_, error);
#endif
}

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32 && USE_ESPNOW2MQTT_USB && USE_OTA
