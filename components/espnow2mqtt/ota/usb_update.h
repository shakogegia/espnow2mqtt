#pragma once

#include "esphome/core/defines.h"

#if defined(USE_ESP32) && defined(USE_ESPNOW2MQTT_USB) && defined(USE_OTA)

#include <cstdint>
#include <string>

#include "esphome/components/ota/ota_backend.h"
#include "esphome/components/ota/ota_backend_factory.h"

#include "../usb_connection.h"

namespace esphome::espnow2mqtt {

/// Writes the firmware that the computer at the other end of the cable has downloaded.
class UsbUpdate final : public ota::OTAComponent, public UsbUpdater {
 public:
  void set_manifest(const char *manifest) { this->manifest_ = manifest; }
  void dump_config() override;

  const char *manifest() const override { return this->manifest_; }
  std::string start(uint32_t size, const std::string &md5) override;
  std::string write(uint32_t offset, e2m::ByteView data) override;
  std::string finish() override;
  void stop() override;
  bool is_running() const override { return this->backend_ != nullptr; }

 private:
  std::string fail_(ota::OTAResponseTypes error);
  void notify_(ota::OTAState state, uint8_t error = 0);

  const char *manifest_{""};
  ota::OTABackendPtr backend_;
  uint32_t size_{0};
  uint32_t written_{0};
};

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32 && USE_ESPNOW2MQTT_USB && USE_OTA
