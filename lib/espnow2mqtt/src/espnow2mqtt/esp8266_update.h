#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>

#include "espnow2mqtt/device.h"
#include "espnow2mqtt/firmware.h"

namespace e2m {

// The whole flash of an ESP8266, from address 0. Offsets and sizes can be divided by 4.
class Esp8266Flash {
 public:
  static constexpr uint32_t kSector = 4096;

  virtual bool read(uint32_t at, uint8_t* out, size_t size) = 0;
  virtual bool write(uint32_t at, const uint8_t* data, size_t size) = 0;
  virtual bool erase(uint32_t sector) = 0;

 protected:
  ~Esp8266Flash() = default;
};

// Whether this is a whole firmware for an ESP8266, as the Arduino core builds it: the
// bootloader, then the app, with the length and a CRC of everything in it. The signature says
// who made a firmware, but not that it is for this chip.
//
// flash_config is byte 3 of the firmware that runs. A firmware for another size of flash
// would look for the pairing in another place.
bool is_esp8266_image(uint32_t size, uint8_t flash_config,
                      const std::function<bool(uint32_t offset, uint8_t* out, size_t size)>& read);

// Keeps a new firmware in the free flash behind the one that runs, until it is complete.
//
// After a restart, the bootloader copies it over the old one. So an ESP8266 can't go back,
// and this is the last moment to find a firmware that can't start.
class Esp8266Update {
 public:
  explicit Esp8266Update(Esp8266Flash& flash) : flash_(flash) {}

  // As DevicePort::store_firmware(). The old firmware is in front of old_end, and the
  // new one has to fit between that and room_end.
  std::optional<UpdateProblem> store(const FirmwarePart& part, uint32_t old_end, uint32_t room_end);

  // Where the firmware is, after the last part is stored.
  uint32_t start() const { return start_; }

 private:
  bool write(uint32_t at, const Bytes& data);
  bool is_whole(uint32_t size) const;

  Esp8266Flash& flash_;
  uint32_t start_ = 0;
  uint32_t stored_ = 0;
  uint8_t board_header_[4] = {};  // the first bytes of the firmware that runs
  uint8_t flash_mode_ = 0;        // of the new firmware as it was signed
};

}  // namespace e2m
