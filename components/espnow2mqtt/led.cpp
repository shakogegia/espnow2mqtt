#include "led.h"

#ifdef USE_ESP32

#include <driver/gpio.h>
#include <esp_private/esp_gpio_reserve.h>
#include <soc/io_mux_reg.h>
#include <soc/uart_pins.h>
#if __has_include(<soc/usb_pins.h>)
#include <soc/usb_pins.h>
#endif

#include <utility>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::espnow2mqtt {

static const char *const TAG = "espnow2mqtt.led";

static constexpr const char *NVS_ON = "led";       // u32, 1 for on
static constexpr const char *NVS_PIN = "led_pin";  // u32, only if Home Assistant has set it
// In NVS_PIN, above the number of the pin
static constexpr uint32_t INVERTED = 0x100;
static constexpr uint32_t COLOR = 0x200;
static constexpr uint32_t NUMBER = 0xFF;

static constexpr uint32_t BLINK_MS = 300;  // on, and as long off
static constexpr uint32_t BLINKS = 3;

/// If the LED is lit now. The signals have to look different to someone who doesn't measure them.
static bool is_lit(LedSignal signal, uint32_t now) {
  switch (signal) {
    case LedSignal::NO_NETWORK:  // fast
      return now % 250 < 125;
    case LedSignal::NO_MQTT:  // twice, then a break
      return now % 2000 < 600 && now % 400 < 200;
    default:  // slowly
      return now % 2000 < 1000;
  }
}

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

/// A sentence for the user, or nullptr if an LED can be on the pin. The bridge can't know what else the board has.
static const char *why_not(int32_t pin) {
  // The macro shifts by the number, so it needs one that exists
  if (pin >= GPIO_NUM_MAX || !GPIO_IS_VALID_OUTPUT_GPIO(pin))
    return "This chip has no pin with that number that can drive an LED";
  if (pin == FLASH_POWER || esp_gpio_is_reserved(1ULL << pin))
    return "The bridge's flash memory needs this pin";
  if (pin == USB_PINS[0] || pin == USB_PINS[1])
    return "The board's USB connector needs this pin";
  if (pin == U0TXD_GPIO_NUM || pin == U0RXD_GPIO_NUM)
    return "The board's serial port needs this pin";
  if (pin == BOOT_BUTTON)
    return "The board's BOOT button needs this pin";
  return nullptr;
}

static e2m::BridgeLed state_of(uint32_t pin) {
  return {false, static_cast<uint8_t>(pin & NUMBER), (pin & INVERTED) != 0, (pin & COLOR) != 0};
}

void Led::setup(nvs_handle_t flash) {
  this->flash_ = flash;
  uint32_t on = 0, pin = 0;
  nvs_get_u32(flash, NVS_ON, &on);
  if (this->fixed_pin_ != nullptr) {
    this->fixed_pin_->setup();
    this->state_ = e2m::BridgeLed{};
  } else if (this->fixed_color_pin_) {
    if (!this->color_led_.start(*this->fixed_color_pin_))
      return;
    this->state_ = e2m::BridgeLed{};
  } else if (nvs_get_u32(flash, NVS_PIN, &pin) == ESP_OK && why_not(pin & NUMBER) == nullptr && this->use_(pin)) {
    this->state_ = state_of(pin);
  } else {
    return;
  }
  this->state_->on = on != 0;
  this->light_(on != 0);
}

void Led::light_(bool on) {
  this->lit_ = on;
  if (this->color_led_.is_started()) {
    this->color_led_.write(on);
    return;
  }
  (this->in_use_ ? &this->own_pin_ : this->fixed_pin_)->digital_write(on);
}

bool Led::use_(uint32_t pin) {
  this->number_ = pin;
  if (pin & COLOR) {
    this->lit_ = false;
    return this->in_use_ = this->color_led_.start(pin & NUMBER);
  }
  this->own_pin_.set_pin(static_cast<gpio_num_t>(pin & NUMBER));
  this->own_pin_.set_inverted((pin & INVERTED) != 0);
  this->own_pin_.set_drive_strength(GPIO_DRIVE_CAP_2);
  this->own_pin_.set_flags(gpio::FLAG_OUTPUT);
  this->own_pin_.setup();
  this->in_use_ = true;
  this->light_(false);
  return true;
}

bool Led::uses_(int32_t number) const {
  return this->in_use_ && static_cast<int32_t>(this->number_ & NUMBER) == number;
}

void Led::release_() {
  if (this->in_use_) {
    if (this->number_ & COLOR) {
      this->color_led_.stop();
    } else {
      this->own_pin_.pin_mode(gpio::FLAG_NONE);
    }
    // ESP-IDF counts every output as reserved, and why_not() would take it for a pin of the flash
    esp_gpio_revoke(1ULL << (this->number_ & NUMBER));
  }
  this->in_use_ = false;
  this->blinking_since_.reset();
}

/// Without the LED until the next restart
void Led::drop_(const char *error) {
  this->error_ = error;
  this->release_();
  this->changed_ = true;
  this->state_.reset();
}

void Led::set_pin(int32_t number, bool inverted, bool color) {
  this->error_.clear();
  if (this->flash_ == 0) {
    this->error_ = "The bridge could not start. Its log says why";
  } else if (this->is_fixed_()) {
    this->error_ = "The LED's pin is in the bridge's YAML, so change it there";
  } else if (number < 0) {
    this->release_();
    this->changed_ = this->state_.has_value();
    this->state_.reset();
    esp_err_t err = nvs_erase_key(this->flash_, NVS_PIN);
    if (err == ESP_OK)
      err = nvs_commit(this->flash_);
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND)
      this->error_ = "The bridge can't write to its flash";
  } else if (const char *reason = this->uses_(number) ? nullptr : why_not(number)) {
    this->error_ = reason;
  } else if (color && !ColorLed::is_supported()) {
    this->error_ = "This chip can't control a color LED";
  } else {
    ESP_LOGI(TAG, "Trying the %sLED on GPIO%d", color ? "color " : "", static_cast<int>(number));
    this->release_();
    if (this->use_(static_cast<uint32_t>(number) | (color ? COLOR : inverted ? INVERTED : 0))) {
      this->blinking_since_ = millis();
    } else {
      this->drop_("The bridge can't control a color LED now. Its log says why");
    }
  }
}

bool Led::loop(LedSignal signal) {
  if (this->blinking_since_) {
    const uint32_t step = (millis() - *this->blinking_since_) / BLINK_MS;
    this->light_(step < 2 * BLINKS && step % 2 == 0);
    if (step >= 2 * BLINKS)
      this->finish_();
  } else if (this->state_) {
    const bool on = signal == LedSignal::NONE ? this->state_->on : is_lit(signal, millis());
    if (on != this->lit_)
      this->light_(on);
  }
  return std::exchange(this->changed_, false);
}

void Led::finish_() {
  this->blinking_since_.reset();
  this->changed_ = true;
  this->state_ = state_of(this->number_);
  esp_err_t err = nvs_set_u32(this->flash_, NVS_ON, 0);
  if (err == ESP_OK)
    err = nvs_set_u32(this->flash_, NVS_PIN, this->number_);
  if (err == ESP_OK)
    err = nvs_commit(this->flash_);
  if (err == ESP_OK)
    return;
  ESP_LOGE(TAG, "Can't save the pin of the LED: %s", esp_err_to_name(err));
  this->drop_("The bridge can't write to its flash");
}

void Led::turn(bool on) {
  // While it blinks, the switch is still that of the pin before
  if (!this->state_ || this->blinking_since_)
    return;
  this->state_->on = on;  // loop() shows it, unless there is a signal
  esp_err_t err = nvs_set_u32(this->flash_, NVS_ON, on);
  if (err == ESP_OK)
    err = nvs_commit(this->flash_);
  if (err != ESP_OK)
    ESP_LOGW(TAG, "Can't save the state of the LED, a restart would lose it: %s", esp_err_to_name(err));
}

void Led::dump_config() const {
  LOG_PIN("  LED: ", this->fixed_pin_);
  if (this->fixed_color_pin_)
    ESP_LOGCONFIG(TAG, "  Color LED: GPIO%u", static_cast<unsigned>(*this->fixed_color_pin_));
  if (this->in_use_)
    ESP_LOGCONFIG(TAG, "  %s: GPIO%u%s", this->number_ & COLOR ? "Color LED" : "LED",
                  static_cast<unsigned>(this->number_ & NUMBER), this->number_ & INVERTED ? ", inverted" : "");
}

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
