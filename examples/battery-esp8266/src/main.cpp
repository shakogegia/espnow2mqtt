// An ESP8266 on a battery, such as a D1 mini or a NodeMCU. It wakes every few
// minutes, reports its supply voltage, picks up commands and goes back to deep
// sleep.
//
// Flash it first. Then connect D0 (GPIO16) to RST, or it never wakes, and take the
// power off and on. Take the wire off again before you flash it the next time.
// A button from RST to GND wakes it at once.
//
// A new device looks for a bridge for a minute after the power comes on: turn on
// "Pair new devices" in Home Assistant first. To try again, take the power off
// and on. A reset won't do, because while the chip sleeps, it looks like a
// normal wake. To pair it with another bridge, hold FLASH (D3) right after the
// power comes on.

#include <Arduino.h>

#include "espnow2mqtt/esp8266_device.h"

using namespace e2m;

ADC_MODE(ADC_VCC);  // measures the supply, so A0 must stay unconnected

constexpr uint8_t kFlashButton = 0;  // D3. The boards have one on it.
constexpr uint64_t kSleepMs = 5 * 60000;

Esp8266Device device({
    .name = "ESP8266 battery example",
    .model = "ESP8266",
    .sw_version = "1.0.0",
    .expire_after_s = 20 * 60,
});

void setup() {
  Serial.begin(115200);
  pinMode(kFlashButton, INPUT_PULLUP);
  device.on_log([](const char* text) { Serial.println(text); });

  const uint8_t voltage = device.add({
      .kind = EntityKind::Sensor,
      .key = "voltage",
      .name = "Supply voltage",
      .unit = "V",
      .device_class = "voltage",
      .state_class = "measurement",
      .entity_category = "diagnostic",
      .decimals = 2,
  });

  device.begin();
  if (device.wake_reason() == WakeReason::Reset) {
    delay(1000);  // FLASH held while the power comes on starts the flash mode instead
    if (digitalRead(kFlashButton) == LOW) device.pair();
  }
  device.set(voltage, ESP.getVcc() / 1000.0f);
}

void loop() {
  device.sleep({.ms = kSleepMs});
  device.loop();
  delay(1);
}
