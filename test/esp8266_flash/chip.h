// An ESP8266 as far as its flash goes, for the real storage code of a device: the library's
// port, ESPHome's preferences and the component between them. The flash loses its power
// in the middle of a write or an erase, as a real one does.
//
// Every start of the chip is a process of its own, because the code under test keeps what
// it knows about the flash for as long as it runs. The chip is memory that they share.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

namespace chip {

constexpr uint32_t kSector = 4096;
constexpr uint32_t kFlashAddress = 0x40200000;  // where the chip shows its flash
constexpr uint32_t kMaxFlash = 4 << 20;

// From the linker script of the firmware that runs, as addresses.
struct Layout {
  uint32_t flash_size;
  uint32_t fs_start;
  uint32_t fs_end;
  uint32_t eeprom_start;
};
// What PlatformIO takes for a D1 mini and for an ESP-01, the same with a file system of
// 64 KB, and what ESPHome takes for 4 MB and 1 MB. The firmware files that make
// examples-esp8266 and make esphome-esp8266 build have these addresses.
constexpr Layout kArduino4m = {4 << 20, 0x40500000, 0x405fa000, 0x405fb000};
constexpr Layout kArduino1m = {1 << 20, 0x402bb000, 0x402fb000, 0x402fb000};
constexpr Layout kArduino1m64 = {1 << 20, 0x402eb000, 0x402fb000, 0x402fb000};
constexpr Layout kEsphome4m = {4 << 20, 0x405fb000, 0x405fb000, 0x405fb000};
constexpr Layout kEsphome1m = {1 << 20, 0x402fb000, 0x402fb000, 0x402fb000};

// The order for the bootloader to copy a firmware, as the core's eboot_command.
struct Order {
  bool waits;
  uint32_t from;
  uint32_t size;
};

struct Chip {
  Layout layout;
  uint32_t sketch_size;  // of the firmware that runs
  Order order;
  uint64_t steps;        // writes and erases since the last start
  int64_t steps_left;    // until the power is lost in the middle of one, or -1
  uint32_t random;
  uint32_t notes[16];    // from the firmware to the test, which is another process
  uint8_t flash[kMaxFlash];
};

Chip& the();

// A new chip with an empty flash.
void make(const Layout& layout);
// What a computer does over USB: writes a firmware to the start of the flash.
void install_over_usb(const uint8_t* image, uint32_t size, const Layout& layout);
// The power comes on. `firmware` runs until it returns or the power is lost at the given
// write or erase, counted from 0. Returns false if the power was lost.
bool power_on(const std::function<void()>& firmware, int64_t lost_at = -1);
// What the bootloader does at a start: a firmware that waits replaces the old one.
// Returns whether one did.
bool boot();

bool read(uint32_t at, void* out, size_t size);
bool write(uint32_t at, const void* data, size_t size);
bool erase(uint32_t sector);

// The RTC memory, which ESPHome reads at its real address.
uint32_t* rtc_memory();

}  // namespace chip
