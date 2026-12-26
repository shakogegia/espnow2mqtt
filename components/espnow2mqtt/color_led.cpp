#include "color_led.h"

#ifdef USE_ESP32

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::espnow2mqtt {

#ifdef SOC_RMT_SUPPORTED

static const char *const TAG = "espnow2mqtt.led";

static constexpr uint32_t TICKS_PER_SECOND = 10 * 1000 * 1000;
// In ticks of 0.1 us. Every bit is a pulse and a pause, and a 1 has the longer pulse. ESP-IDF's example for a WS2812 has
// the same numbers.
static constexpr uint16_t SHORT = 3;
static constexpr uint16_t LONG = 9;

// At full power it would light up the room. The driver reads these while it sends them.
static constexpr uint8_t WHITE[] = {16, 16, 16};
static constexpr uint8_t DARK[] = {0, 0, 0};
static constexpr int SENT_WITHIN_MS = 10;  // it takes 30 us
/// The LED shows a color after this pause. It takes one that comes sooner for the next LED in a row, and ignores it.
static constexpr uint32_t PAUSE_US = 300;

bool ColorLed::is_supported() { return true; }

bool ColorLed::start(int32_t pin) {
  rmt_tx_channel_config_t channel = {};
  channel.gpio_num = static_cast<gpio_num_t>(pin);
  channel.clk_src = RMT_CLK_SRC_DEFAULT;
  channel.resolution_hz = TICKS_PER_SECOND;
  channel.mem_block_symbols = SOC_RMT_MEM_WORDS_PER_CHANNEL;
  channel.trans_queue_depth = 4;
  rmt_bytes_encoder_config_t bits = {};
  bits.bit0.level0 = bits.bit1.level0 = 1;
  bits.bit0.duration0 = bits.bit1.duration1 = SHORT;
  bits.bit0.duration1 = bits.bit1.duration0 = LONG;
  bits.flags.msb_first = 1;

  esp_err_t err = rmt_new_tx_channel(&channel, &this->channel_);
  if (err == ESP_OK)
    err = rmt_new_bytes_encoder(&bits, &this->encoder_);
  if (err == ESP_OK)
    err = rmt_enable(this->channel_);
  this->started_ = err == ESP_OK;
  if (this->started_) {
    this->write(false);
    return true;
  }
  ESP_LOGE(TAG, "Can't use the color LED: %s", esp_err_to_name(err));
  this->stop();
  return false;
}

void ColorLed::write(bool on) {
  if (!this->started_)
    return;
  rmt_tx_wait_all_done(this->channel_, SENT_WITHIN_MS);
  delayMicroseconds(PAUSE_US);
  rmt_transmit_config_t once = {};
  once.flags.queue_nonblocking = 1;
  const uint8_t *color = on ? WHITE : DARK;
  esp_err_t err = rmt_transmit(this->channel_, this->encoder_, color, sizeof(WHITE), &once);
  if (err != ESP_OK)
    ESP_LOGW(TAG, "Can't switch the color LED: %s", esp_err_to_name(err));
}

void ColorLed::stop() {
  if (this->started_) {
    this->write(false);
    rmt_tx_wait_all_done(this->channel_, SENT_WITHIN_MS);
    delayMicroseconds(PAUSE_US);
    rmt_disable(this->channel_);
  }
  this->started_ = false;
  if (this->encoder_ != nullptr)
    rmt_del_encoder(this->encoder_);
  if (this->channel_ != nullptr)
    rmt_del_channel(this->channel_);
  this->encoder_ = nullptr;
  this->channel_ = nullptr;
}

#else  // such as an ESP32-C2

bool ColorLed::is_supported() { return false; }
bool ColorLed::start(int32_t pin) { return false; }
void ColorLed::write(bool on) {}
void ColorLed::stop() {}

#endif  // SOC_RMT_SUPPORTED

}  // namespace esphome::espnow2mqtt

#endif  // USE_ESP32
