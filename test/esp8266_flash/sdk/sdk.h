// What the storage code of a device uses from the ESP8266 core and its SDK, on the chip of
// chip.h. The radio is there to compile and does nothing.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "../chip.h"

inline void os_printf(const char*, ...) {}
#define PROGMEM

inline void delay(uint32_t) {}
inline void delayMicroseconds(uint32_t) {}
inline uint64_t micros64() { return 0; }

struct rst_info {
  uint32_t reason;
};
// As in the SDK's user_interface.h
constexpr uint32_t REASON_DEFAULT_RST = 0;
constexpr uint32_t REASON_WDT_RST = 1;
constexpr uint32_t REASON_EXCEPTION_RST = 2;
constexpr uint32_t REASON_SOFT_WDT_RST = 3;
constexpr uint32_t REASON_SOFT_RESTART = 4;
constexpr uint32_t REASON_DEEP_SLEEP_AWAKE = 5;
constexpr uint32_t REASON_EXT_SYS_RST = 6;

struct EspClass {
  bool flashRead(uint32_t at, uint32_t* out, size_t size) { return chip::read(at, out, size); }
  bool flashRead(uint32_t at, uint8_t* out, size_t size) { return chip::read(at, out, size); }
  bool flashWrite(uint32_t at, const uint32_t* data, size_t size) { return chip::write(at, data, size); }
  bool flashWrite(uint32_t at, const uint8_t* data, size_t size) { return chip::write(at, data, size); }
  bool flashEraseSector(uint32_t sector) { return chip::erase(sector); }
  uint32_t getSketchSize() { return chip::the().sketch_size; }
  bool checkFlashConfig() { return true; }
  void wdtFeed() {}
  uint32_t random() { return 4; }
  uint32_t getCycleCount() { return 4; }
  rst_info* getResetInfoPtr() {
    static rst_info info{};
    return &info;
  }
  bool rtcUserMemoryRead(uint32_t word, uint32_t* out, size_t size) {
    std::memcpy(out, chip::rtc_memory() + word, size);
    return true;
  }
  bool rtcUserMemoryWrite(uint32_t word, const uint32_t* data, size_t size) {
    std::memcpy(chip::rtc_memory() + word, data, size);
    return true;
  }
  void deepSleep(uint64_t) {}
  uint64_t deepSleepMax() { return 0; }
  void restart() {}
};
inline EspClass ESP;

// flash_hal.h
#define FS_start (chip::the().layout.fs_start)
#define EEPROM_start (chip::the().layout.eeprom_start)

// esp8266_peri.h: the pins say that the chip started from its flash
#define GPI (uint32_t{3} << 16)

// eboot_command.h
constexpr uint32_t ACTION_COPY_RAW = 1;
struct eboot_command {
  uint32_t magic;
  uint32_t action;
  uint32_t args[29];
  uint32_t crc32;
};
inline void eboot_command_clear() { chip::the().order = {}; }
inline void eboot_command_write(eboot_command* order) {
  chip::the().order = {order->action == ACTION_COPY_RAW && order->args[1] == 0, order->args[0],
                       order->args[2]};
}

// bearssl.h
constexpr size_t br_sha256_SIZE = 32;
struct br_sha256_context {};
inline void br_sha256_init(br_sha256_context*) {}
inline void br_sha256_update(br_sha256_context*, const void*, size_t) {}
inline void br_sha256_out(const br_sha256_context*, void* out) { std::memset(out, 4, br_sha256_SIZE); }

// user_interface.h and espnow.h
enum { NULL_MODE, STATION_MODE };
enum { STATION_IF };
enum { NONE_SLEEP_T };
enum { WIFI_COUNTRY_POLICY_AUTO, WIFI_COUNTRY_POLICY_MANUAL };
enum { ESP_NOW_ROLE_COMBO = 3 };
struct wifi_country_t {
  char cc[3];
  uint8_t schan;
  uint8_t nchan;
  uint8_t policy;
};
inline uint8_t wifi_get_opmode() { return STATION_MODE; }
inline bool wifi_set_opmode_current(uint8_t) { return true; }
inline bool wifi_get_macaddr(uint8_t, uint8_t* mac) { return std::memset(mac, 0x24, 6) != nullptr; }
inline int wifi_fpm_get_sleep_type() { return NONE_SLEEP_T; }
inline void wifi_fpm_do_wakeup() {}
inline void wifi_fpm_close() {}
inline bool wifi_station_set_reconnect_policy(bool) { return true; }
inline bool wifi_station_disconnect() { return true; }
inline bool wifi_set_country(wifi_country_t*) { return true; }
inline bool wifi_set_sleep_type(int) { return true; }
inline bool wifi_set_channel(uint8_t) { return true; }
inline int esp_now_init() { return 0; }
inline int esp_now_deinit() { return 0; }
inline int esp_now_set_self_role(uint8_t) { return 0; }
inline int esp_now_register_recv_cb(void (*)(uint8_t*, uint8_t*, uint8_t)) { return 0; }
inline int esp_now_add_peer(uint8_t*, uint8_t, uint8_t, uint8_t*, uint8_t) { return 0; }
inline int esp_now_send(uint8_t*, uint8_t*, size_t) { return 0; }

// spi_flash.h and c_types.h, for ESPHome
constexpr uint32_t SPI_FLASH_SEC_SIZE = chip::kSector;
enum SpiFlashOpResult { SPI_FLASH_RESULT_OK, SPI_FLASH_RESULT_ERR };
inline SpiFlashOpResult spi_flash_read(uint32_t at, uint32_t* out, uint32_t size) {
  return chip::read(at, out, size) ? SPI_FLASH_RESULT_OK : SPI_FLASH_RESULT_ERR;
}
inline SpiFlashOpResult spi_flash_write(uint32_t at, uint32_t* data, uint32_t size) {
  return chip::write(at, data, size) ? SPI_FLASH_RESULT_OK : SPI_FLASH_RESULT_ERR;
}
inline SpiFlashOpResult spi_flash_erase_sector(uint16_t sector) {
  return chip::erase(sector) ? SPI_FLASH_RESULT_OK : SPI_FLASH_RESULT_ERR;
}
// ESPHome takes the address of the linker script's _SPIFFS_end. The Makefile makes that
// name a call of this, so that a test can choose the layout.
extern "C" uint32_t* chip_fs_end();
