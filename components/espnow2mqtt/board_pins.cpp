#include "board_pins.h"

#ifdef USE_ESP32

#include <driver/gpio.h>
#include <esp_private/esp_gpio_reserve.h>
#include <soc/io_mux_reg.h>
#include <soc/uart_pins.h>
#if __has_include(<soc/usb_pins.h>)
#include <soc/usb_pins.h>
#endif

namespace esphome::espnow2mqtt {

#if defined(CONFIG_IDF_TARGET_ESP32) || defined(CONFIG_IDF_TARGET_ESP32S2) || defined(CONFIG_IDF_TARGET_ESP32S3)
static constexpr int32_t BOOT_BUTTON = 0;
#elif defined(CONFIG_IDF_TARGET_ESP32C5)
static constexpr int32_t BOOT_BUTTON = 28;
#elif defined(CONFIG_IDF_TARGET_ESP32S31)
static constexpr int32_t BOOT_BUTTON = 61;
#else
static constexpr int32_t BOOT_BUTTON = 9;
#endif

#if defined(USB_INT_PHY0_DM_GPIO_NUM)
static constexpr int32_t USB_PINS[] = {USB_INT_PHY0_DM_GPIO_NUM, USB_INT_PHY0_DP_GPIO_NUM};
#elif defined(USBPHY_DM_NUM)
static constexpr int32_t USB_PINS[] = {USBPHY_DM_NUM, USBPHY_DP_NUM};
#else
static constexpr int32_t USB_PINS[] = {-1, -1};
#endif

// VDD_SPI, which can be the power of the flash. ESP-IDF doesn't count it among the pins of the flash.
#if defined(CONFIG_IDF_TARGET_ESP32C3)
static constexpr int32_t FLASH_POWER = 11;
#elif defined(CONFIG_IDF_TARGET_ESP32C5)
static constexpr int32_t FLASH_POWER = 19;
#elif defined(CONFIG_IDF_TARGET_ESP32C6)
static constexpr int32_t FLASH_POWER = 27;
#elif defined(CONFIG_IDF_TARGET_ESP32C61)
static constexpr int32_t FLASH_POWER = 21;
#else
static constexpr int32_t FLASH_POWER = -1;
#endif

const char *why_not(int32_t pin) {
  // The macro shifts by the number, so it needs one that exists
  if (pin >= GPIO_NUM_MAX || !GPIO_IS_VALID_OUTPUT_GPIO(pin))
    return "This chip has no pin with that number that the bridge can switch";
  // ESP-IDF reserves the pins of the flash, and every output
  if (pin == FLASH_POWER || esp_gpio_is_reserved(1ULL << pin))
    return "The bridge uses this pin already, such as for its flash memory";
  if (pin == USB_PINS[0] || pin == USB_PINS[1])
    return "The board's USB connector needs this pin";
  if (pin == U0TXD_GPIO_NUM || pin == U0RXD_GPIO_NUM)
    return "The board's serial port needs this pin";
  if (pin == BOOT_BUTTON)
    return "The board's BOOT button needs this pin";
  return nullptr;
}

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
