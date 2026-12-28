#include "chip.h"

#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace chip {
namespace {

constexpr int kPowerLost = 77;
constexpr uintptr_t kRtcPage = 0x60001000;
constexpr size_t kRtcUserMemory = 0x200;  // in the page, 512 bytes

void* shared(void* at, size_t size) {
  const int fixed = at == nullptr ? 0 : MAP_FIXED_NOREPLACE;
  void* memory = mmap(at, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS | fixed, -1, 0);
  if (memory == MAP_FAILED || (at != nullptr && memory != at)) {
    std::perror("mmap");
    std::abort();
  }
  return memory;
}

uint32_t next_random() {
  uint32_t& x = the().random;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  return x;
}

bool in_flash(uint32_t at, size_t size) {
  return at <= the().layout.flash_size && size <= the().layout.flash_size - at;
}

// A NOR flash can only clear bits, until the sector is erased.
void program(uint32_t at, const uint8_t* data, size_t size) {
  for (size_t i = 0; i < size; ++i) the().flash[at + i] &= data[i];
}

// Whether the power is lost in this write or erase
bool is_last_step() {
  Chip& chip = the();
  ++chip.steps;
  if (chip.steps_left == 0) return true;
  if (chip.steps_left > 0) --chip.steps_left;
  return false;
}

}  // namespace

Chip& the() {
  static Chip* const chip = static_cast<Chip*>(shared(nullptr, sizeof(Chip)));
  return *chip;
}

uint32_t* rtc_memory() {
  static void* const page = shared(reinterpret_cast<void*>(kRtcPage), 4096);
  return reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(page) + kRtcUserMemory);
}

void make(const Layout& layout) {
  Chip& chip = the();
  std::memset(&chip, 0, offsetof(Chip, flash));
  std::memset(chip.flash, 0xff, sizeof chip.flash);
  std::memset(rtc_memory(), 0, kRtcUserMemory);
  chip.layout = layout;
  chip.steps_left = -1;
  chip.random = 0x2545f491;
}

void install_over_usb(const uint8_t* image, uint32_t size, const Layout& layout) {
  Chip& chip = the();
  chip.layout = layout;
  chip.sketch_size = size;
  chip.order = {};
  const uint32_t sectors = (size + kSector - 1) / kSector;
  std::memset(chip.flash, 0xff, sectors * kSector);
  std::memcpy(chip.flash, image, size);
}

bool power_on(const std::function<void()>& firmware, int64_t lost_at) {
  Chip& chip = the();
  rtc_memory();
  chip.steps = 0;
  chip.steps_left = lost_at;
  std::fflush(nullptr);
  const pid_t child = fork();
  if (child == 0) {
    firmware();
    std::fflush(nullptr);
    _exit(0);
  }
  int status = 0;
  if (child < 0 || waitpid(child, &status, 0) != child || !WIFEXITED(status) ||
      (WEXITSTATUS(status) != 0 && WEXITSTATUS(status) != kPowerLost)) {
    std::fprintf(stderr, "the firmware crashed\n");
    std::abort();
  }
  chip.steps_left = -1;
  if (WEXITSTATUS(status) == 0) return true;
  chip.order = {};  // it is in RTC memory
  std::memset(rtc_memory(), 0, kRtcUserMemory);
  return false;
}

bool boot() {
  Chip& chip = the();
  if (!chip.order.waits) return false;
  const uint32_t sectors = (chip.order.size + kSector - 1) / kSector;
  std::memset(chip.flash, 0xff, sectors * kSector);
  std::memmove(chip.flash, chip.flash + chip.order.from, chip.order.size);
  chip.sketch_size = chip.order.size;
  chip.order = {};
  return true;
}

bool read(uint32_t at, void* out, size_t size) {
  if (!in_flash(at, size)) return false;
  std::memcpy(out, the().flash + at, size);
  return true;
}

bool write(uint32_t at, const void* data, size_t size) {
  if (!in_flash(at, size)) return false;
  const uint8_t* bytes = static_cast<const uint8_t*>(data);
  if (is_last_step()) {
    // Some of it is written, and the bits of one word only in part
    const size_t written = next_random() % (size + 1) & ~size_t{3};
    program(at, bytes, written);
    for (size_t i = written; i < written + 4 && i < size; ++i) {
      const uint8_t half = static_cast<uint8_t>(bytes[i] | next_random());
      program(at + i, &half, 1);
    }
    _exit(kPowerLost);
  }
  program(at, bytes, size);
  return true;
}

bool erase(uint32_t sector) {
  if (!in_flash(sector * kSector, kSector)) return false;
  uint8_t* bytes = the().flash + sector * kSector;
  if (is_last_step()) {
    // Not at all, or only some of the bits are back to 1
    const uint32_t how = next_random() % 3;
    for (size_t i = 0; how != 0 && i < kSector; ++i) {
      bytes[i] |= static_cast<uint8_t>(how == 1 ? next_random() : next_random() | next_random());
    }
    _exit(kPowerLost);
  }
  std::memset(bytes, 0xff, kSector);
  return true;
}

}  // namespace chip

extern "C" uint32_t* chip_fs_end();
uint32_t* chip_fs_end() { return reinterpret_cast<uint32_t*>(uintptr_t{chip::the().layout.fs_end}); }
