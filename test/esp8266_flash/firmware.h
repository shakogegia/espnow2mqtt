// A firmware of one version of the library, as far as it uses the flash. The test has the
// released one and this one, and each start of the chip runs one of them.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace chip {

// The DeviceFlash of both versions. A bridge is a number: its key and address are made of it.
struct Saved {
  uint8_t bridge = 0;  // 0 if the device isn't paired
  uint32_t epoch = 0;
};

class Firmware {
 public:
  virtual ~Firmware() = default;
  // Without a value, the device does nothing and restarts.
  virtual std::optional<Saved> load() = 0;
  virtual bool save(const Saved& saved) = 0;
  // A new firmware over ESP-NOW, from the first part to the order for the bootloader.
  virtual bool update(const std::vector<uint8_t>& image) = 0;
  // Under ESPHome: another component, such as a switch, saves its state.
  virtual bool save_other(uint32_t value) = 0;
};

enum class Framework { Arduino, Esphome };

// Call one of them once in a start of the chip.
std::unique_ptr<Firmware> start_released(Framework framework);  // FLASH_RELEASE of the Makefile
std::unique_ptr<Firmware> start_this(Framework framework);

}  // namespace chip
