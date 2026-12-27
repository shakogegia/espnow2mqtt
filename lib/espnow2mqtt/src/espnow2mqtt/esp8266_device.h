#pragma once

#include <optional>
#include <utility>

#include "espnow2mqtt/device_driver.h"

namespace e2m {

// The radio, flash and RTC memory of an ESP8266 with the Arduino core. The
// radio is its own: nothing else may use Wi-Fi.
//
// It keeps the pairing in the flash sector of Arduino's EEPROM library, so a
// sketch can't use that library as well. A second copy is in the last sector in
// front of the file system, where the core's own updates over Wi-Fi put a new
// firmware. Such an update costs only that copy, and the next save makes it again.
// It also takes the last bytes of the RTC user memory. A framework with its own
// storage can override those four.
class Esp8266Port : public DevicePort {
 public:
  Esp8266Port() : Esp8266Port(true) {}

  Mac mac() override;
  uint64_t now_ms() override;
  // Timer for every wake: the timer and a button both wake this chip with a
  // reset, and it can't tell which one it was.
  WakeReason wake_reason() override;
  StartReason start_reason() override;

  DeviceRtc take_rtc() override;
  void keep_rtc(const DeviceRtc& rtc) override;
  std::optional<DeviceFlash> load() override;
  bool save(const DeviceFlash& flash) override;

  bool start_radio(bool hears_devices) override;
  void stop_radio() override;
  void set_channel(uint8_t channel) override;
  void send(const Frame& frame) override;
  std::optional<HeardFrame> receive() override;

  // Wakes only if GPIO16 (D0) is connected to RST, and after about 3 hours at
  // the latest. A button can wake it from RST to GND, but Sleep::pins can't.
  void deep_sleep(const Sleep& sleep) override;

  // The new firmware waits in the free flash behind the old one until it is complete. After
  // the restart, the bootloader copies it over the old one, so there is no way back.
  bool can_update() override { return true; }
  bool keeps_old_firmware() override { return false; }
  // It has one processor, and nothing else runs on it while the flash is busy.
  bool hears_while_storing() override { return false; }
  std::optional<UpdateProblem> store_firmware(const FirmwarePart& part) override;

  void restart() override;
  void log(const char* text) override;

 protected:
  // Without the EEPROM sector, for a framework that keeps its own data there. Both
  // copies are then in the last sectors in front of the file system.
  explicit Esp8266Port(bool has_eeprom_sector) : has_eeprom_sector_(has_eeprom_sector) {}

  // Whether load() and save() have a place in the flash. Without the EEPROM sector,
  // a firmware that fills the flash leaves none.
  bool has_flash();
  // Whether the last load() found what a save() had put there.
  bool found_saved();

 private:
  const bool has_eeprom_sector_;
};

Esp8266Port& esp8266_port();

// A device on an ESP8266. There can be one per chip.
class Esp8266Device : public DeviceDriver {
 public:
  explicit Esp8266Device(DeviceOptions options)
      : DeviceDriver(esp8266_port(), std::move(options)) {}
};

}  // namespace e2m
