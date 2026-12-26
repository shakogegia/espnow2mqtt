// A remote control on a battery. A press wakes it. It tells Home Assistant which
// button it was and goes back to deep sleep.
//
// Connect each button between its pin and 3V3, not GND. Then this works with any
// number of buttons on every chip. See "Wake pins" in docs/arduino.md.
//
// A new device looks for a bridge for a minute: turn on "Pair new devices" in Home
// Assistant first. To try again, or to pair it with another bridge, hold BOOT
// while it starts.

#include <Arduino.h>

#include "espnow2mqtt/esp32_device.h"

using namespace e2m;

struct Button {
  uint8_t gpio;
  const char* key;
  const char* name;
};

// Pins that can wake the chip and don't choose how it starts.
constexpr Button kButtons[] = {
#if CONFIG_IDF_TARGET_ESP32
    {25, "button_1", "Button 1"},
    {26, "button_2", "Button 2"},
    {27, "button_3", "Button 3"},
    {33, "button_4", "Button 4"},
#elif CONFIG_IDF_TARGET_ESP32C3
    {0, "button_1", "Button 1"},
    {1, "button_2", "Button 2"},
    {3, "button_3", "Button 3"},
    {4, "button_4", "Button 4"},
#elif CONFIG_IDF_TARGET_ESP32C5
    {0, "button_1", "Button 1"},
    {1, "button_2", "Button 2"},
    {4, "button_3", "Button 3"},
    {5, "button_4", "Button 4"},
#elif CONFIG_IDF_TARGET_ESP32S2 || CONFIG_IDF_TARGET_ESP32S3
    {4, "button_1", "Button 1"},
    {5, "button_2", "Button 2"},
    {6, "button_3", "Button 3"},
    {7, "button_4", "Button 4"},
#else
    {0, "button_1", "Button 1"},
    {1, "button_2", "Button 2"},
    {2, "button_3", "Button 3"},
    {3, "button_4", "Button 4"},
#endif
};

Esp32Device device({.name = "Remote example", .model = ESP.getChipModel(), .sw_version = "1.0.0"});

void setup() {
  Serial.begin(115200);
  pinMode(BOOT_PIN, INPUT_PULLUP);
  device.on_log([](const char* text) { Serial.println(text); });

  uint8_t events[std::size(kButtons)];
  for (size_t i = 0; i < std::size(kButtons); ++i) {
    events[i] = device.add({
        .kind = EntityKind::Event,
        .key = kButtons[i].key,
        .name = kButtons[i].name,
        .device_class = "button",
        .options = {"press"},
    });
  }

  device.begin();
  if (device.wake_reason() == WakeReason::Reset) {
    delay(1000);  // BOOT held during the reset itself starts the flash mode instead
    if (digitalRead(BOOT_PIN) == LOW) device.pair();
  }
  // A button that is still held when the device goes to sleep wakes it again when
  // it is let go. That is a wake on LOW, so it isn't a second press.
  for (size_t i = 0; i < std::size(kButtons); ++i) {
    if (device.woke_on(kButtons[i].gpio, HIGH)) device.fire(events[i], "press");
  }
}

void loop() {
  Sleep sleep;
  for (const Button& button : kButtons) sleep.pins.push_back({button.gpio, Pull::Down});
  device.sleep(sleep);
  device.loop();
  delay(1);
}
