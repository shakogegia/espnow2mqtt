// A dimmable light on mains power, such as an LED strip behind a MOSFET. Covers, locks,
// fans and thermostats work the same way, with other attributes: see docs/arduino.md.
//
// A new device looks for a bridge until it finds one: turn on "Pair new devices" in
// Home Assistant. Hold BOOT for 3 seconds to pair it again, with any bridge.

#include <Arduino.h>

#include "espnow2mqtt/esp_device.h"

using namespace e2m;

#ifdef ESP8266
constexpr uint8_t kBootButton = 0;  // FLASH on most boards
const char* const kModel = "ESP8266";
#else
constexpr uint8_t kBootButton = BOOT_PIN;
const char* const kModel = ESP.getChipModel();
#endif

constexpr uint8_t kLed = 4;
constexpr uint32_t kPairAfterMs = 3000;

EspDevice device({
    .name = "Light example",
    .model = kModel,
    .sw_version = "1.0.0",
    // .pairing_code = "",  // 6 random digits, which you enter when you pair it
    .stays_awake = true,
});

uint8_t light;

// The command has only what changes, and attributes() has everything.
void show() {
  const Attributes& now = device.attributes(light);
  const bool on = now.get(Attr::On) == 1.0f;
  analogWrite(kLed, on ? static_cast<int>(now.get(Attr::Brightness).value_or(255)) : 0);
}

void setup() {
  Serial.begin(115200);
  pinMode(kBootButton, INPUT_PULLUP);
  pinMode(kLed, OUTPUT);
#ifdef ESP8266
  analogWriteRange(255);
#endif
  device.on_log([](const char* text) { Serial.println(text); });

  light = device.add({
                         .kind = EntityKind::Light,
                         .key = "light",
                         .name = "Light",
                         .attributes = {{Attr::Brightness}},
                     },
                     [](const Value&) { show(); });

  device.begin();
  device.set(light, Attributes{{Attr::On, false}, {Attr::Brightness, 255}});
  show();
}

void check_button() {
  static uint32_t since = 0;  // it went down, 0 while it's up
  static bool held = false;
  if (digitalRead(kBootButton) == HIGH) {
    since = 0;
    held = false;
    return;
  }
  if (since == 0) since = millis();
  if (!held && millis() - since > kPairAfterMs) {
    held = true;
    device.pair();
  }
}

void loop() {
  check_button();
  device.loop();
  delay(1);
}
