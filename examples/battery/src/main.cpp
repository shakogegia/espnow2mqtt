// A device on a battery. It wakes every few minutes and when its contact opens
// or closes, reports, picks up commands and goes back to deep sleep.
//
// A new device looks for a bridge for a minute: turn on "Pair new devices" in Home
// Assistant first. To try again, or to pair it with another bridge, hold BOOT
// while it starts.

#include <Arduino.h>

#include "espnow2mqtt/esp32_device.h"

using namespace e2m;

constexpr uint8_t kContact = 4;     // to GND. Not every pin can wake the chip.
constexpr uint8_t kBootButton = BOOT_PIN;
constexpr uint64_t kMinuteMs = 60000;

Esp32Device device({.name = "Battery example", .model = ESP.getChipModel(), .sw_version = "1.0.0"});

// Kept in deep sleep. After a power loss it starts with this value again.
RTC_DATA_ATTR float interval_minutes = 5;

bool is_open = false;

void setup() {
  Serial.begin(115200);
  pinMode(kContact, INPUT_PULLUP);
  pinMode(kBootButton, INPUT_PULLUP);
  device.on_log([](const char* text) { Serial.println(text); });

  const uint8_t contact = device.add({
      .kind = EntityKind::BinarySensor,
      .key = "contact",
      .name = "Contact",
      .device_class = "door",
  });
  const uint8_t temperature = device.add({
      .kind = EntityKind::Sensor,
      .key = "temperature",
      .name = "Chip temperature",
      .unit = "°C",
      .device_class = "temperature",
      .state_class = "measurement",
      .decimals = 1,
  });
  const uint8_t interval = device.add(
      {
          .kind = EntityKind::Number,
          .key = "interval",
          .name = "Report interval",
          .unit = "min",
          .entity_category = "config",
          .range = Range{1, 60, 1},
      },
      [](const Value& minutes) { interval_minutes = std::get<float>(minutes); });

  device.begin();
  if (device.wake_reason() == WakeReason::Reset) {
    device.set(interval, interval_minutes);
    delay(1000);  // BOOT held during the reset itself starts the flash mode instead
    if (digitalRead(kBootButton) == LOW) device.pair();
  }
  is_open = digitalRead(kContact) == HIGH;
  device.set(contact, is_open);
  device.set(temperature, temperatureRead());
}

void loop() {
  device.sleep({
      .ms = static_cast<uint64_t>(interval_minutes * kMinuteMs),
      .pins = {WakePin{kContact, Pull::Up, is_open}},
  });
  device.loop();
  delay(1);
}
