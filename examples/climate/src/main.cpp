// Temperature, humidity and air pressure from a BME280, on a battery. The device wakes
// every 5 minutes, reports and goes back to deep sleep.
//
// Connect the sensor's VCC to 3.3 V, GND to GND, and SDA and SCL to the I2C pins of your
// board. In the Arduino IDE, install "Adafruit BME280 Library" in the Library Manager.
// For another sensor, change only the lines with bme.
//
// A new device looks for a bridge for a minute: turn on "Pair new devices" in Home
// Assistant first. To try again, or to pair it with another bridge, hold BOOT
// while it starts.

#include <Adafruit_BME280.h>
#include <Arduino.h>

#include "espnow2mqtt/esp32_device.h"

using namespace e2m;

constexpr uint8_t kBootButton = BOOT_PIN;
constexpr uint64_t kReportEveryMs = 5 * 60 * 1000;

Adafruit_BME280 bme;
Esp32Device device({
    .name = "Climate example",
    .model = ESP.getChipModel(),
    .sw_version = "1.0.0",
    .expire_after_s = 15 * 60,  // without news for this long, the values are unavailable
});

uint8_t add_sensor(const char* key, const char* name, const char* unit, const char* device_class) {
  return device.add({
      .kind = EntityKind::Sensor,
      .key = key,
      .name = name,
      .unit = unit,
      .device_class = device_class,
      .state_class = "measurement",
      .decimals = 1,
  });
}

void setup() {
  Serial.begin(115200);
  pinMode(kBootButton, INPUT_PULLUP);
  device.on_log([](const char* text) { Serial.println(text); });

  const uint8_t temperature = add_sensor("temperature", "Temperature", "°C", "temperature");
  const uint8_t humidity = add_sensor("humidity", "Humidity", "%", "humidity");
  const uint8_t pressure = add_sensor("pressure", "Pressure", "hPa", "atmospheric_pressure");
  device.begin();

  // Most modules have the first address, and those from Adafruit the second one
  if (bme.begin(0x76) || bme.begin(0x77)) {
    // Measures once and sleeps, so the sensor doesn't get warm
    bme.setSampling(Adafruit_BME280::MODE_FORCED);
    bme.takeForcedMeasurement();
    device.set(temperature, bme.readTemperature());
    device.set(humidity, bme.readHumidity());
    device.set(pressure, bme.readPressure() / 100);
  } else {
    Serial.println("no BME280 answers, so check its wires");
  }

  if (device.wake_reason() == WakeReason::Reset) {
    delay(1000);  // BOOT held during the reset itself starts the flash mode instead
    if (digitalRead(kBootButton) == LOW) device.pair();
  }
  device.sleep({.ms = kReportEveryMs});
}

void loop() {
  device.loop();
  delay(1);
}
