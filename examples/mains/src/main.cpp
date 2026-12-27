// A device on mains power that uses everything the bridge offers: a value, an
// event, a switch and a button that it obeys, an action and a watched state.
//
// A new device looks for a bridge until it finds one: turn on "Pair new devices" in
// Home Assistant. Hold BOOT for 3 seconds to pair it again, with any bridge.

#include <Arduino.h>

#include "espnow2mqtt/esp_device.h"

using namespace e2m;

#ifdef ESP8266
constexpr uint8_t kBootButton = 0;  // FLASH on most boards
constexpr uint8_t kLed = 2;
constexpr uint8_t kLedOn = LOW;
const char* const kModel = "ESP8266";
#else
#ifndef LED_BUILTIN
#define LED_BUILTIN 2  // on many boards that don't name their LED
#endif
constexpr uint8_t kBootButton = BOOT_PIN;
constexpr uint8_t kLed = LED_BUILTIN;
constexpr uint8_t kLedOn = HIGH;
const char* const kModel = ESP.getChipModel();
#endif

constexpr uint32_t kReportEveryMs = 10000;
constexpr uint32_t kDebounceMs = 30;
constexpr uint32_t kPairAfterMs = 3000;
constexpr uint32_t kBlinkMs = 250;
constexpr uint8_t kBlinks = 10;

EspDevice device({
    .name = "Mains example",
    .model = kModel,
    .sw_version = "1.0.0",
    // .pairing_code = "",  // 6 random digits, which you enter when you pair it
    .expire_after_s = 60,
    .stays_awake = true,
    // .relay = true,  // pass on the packets of devices that are too far from the bridge
});

uint8_t uptime, button;
uint32_t reported_at = 0;
bool led_on = false;
uint8_t changes_left = 0;  // of the LED while it blinks
uint32_t changed_at = 0;

void show_led(bool on) { digitalWrite(kLed, on ? kLedOn : !kLedOn); }

void setup() {
  Serial.begin(115200);
  pinMode(kBootButton, INPUT_PULLUP);
  pinMode(kLed, OUTPUT);
  show_led(false);
  device.on_log([](const char* text) { Serial.println(text); });

  uptime = device.add({
      .kind = EntityKind::Sensor,
      .key = "uptime",
      .name = "Uptime",
      .unit = "s",
      .device_class = "duration",
      .state_class = "total_increasing",
      .decimals = 0,
  });
  button = device.add({
      .kind = EntityKind::Event,
      .key = "button",
      .name = "Button",
      .device_class = "button",
      .options = {"press"},
  });
  const uint8_t led = device.add({.kind = EntityKind::Switch, .key = "led", .name = "LED"},
                                 [](const Value& on) {
                                   led_on = std::get<bool>(on);
                                   show_led(led_on);
                                 });
  // It blinks, so that you see which of your boards this is
  device.add({.kind = EntityKind::Button,
              .key = "identify",
              .name = "Identify",
              .device_class = "identify",
              .entity_category = "config"},
             [](const Value&) { changes_left = 2 * kBlinks; });
  device.watch("sun.sun", [](const std::optional<std::string>& state) {
    Serial.printf("the sun is %s\n", state ? state->c_str() : "unknown");
  });

  device.begin();
  device.set(led, false);
}

void on_press() {
  device.fire(button, "press");
  device.call({.action = "light.toggle", .entity_id = "light.desk", .data = R"({"transition":1})"});
}

void check_button() {
  static uint32_t since = 0;  // it went down, 0 while it's up
  static bool held = false;
  const uint32_t now = millis();
  if (digitalRead(kBootButton) == LOW) {
    if (since == 0) since = now;
    if (!held && now - since > kPairAfterMs) {
      held = true;
      device.pair();
    }
    return;
  }
  if (since != 0 && !held && now - since > kDebounceMs) on_press();
  since = 0;
  held = false;
}

void blink() {
  if (changes_left == 0 || millis() - changed_at < kBlinkMs) return;
  changed_at = millis();
  --changes_left;
  show_led(changes_left > 0 ? changes_left % 2 == 1 : led_on);
}

void loop() {
  check_button();
  blink();
  if (reported_at == 0 || millis() - reported_at > kReportEveryMs) {
    reported_at = millis();
    device.set(uptime, reported_at / 1000);
  }
  device.loop();
  delay(1);
}
