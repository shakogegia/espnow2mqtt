# Connect an Arduino device

With the library, your own sketch talks to the [bridge](bridges.md). It starts faster than ESPHome, so it suits batteries too. It also works in ESP-IDF projects.

If your sketch sends its values over Wi-Fi and MQTT now, this is what changes:

| Now | With the bridge |
|---|---|
| `WiFi.begin()` and the MQTT client | `device.begin()`, without a network name, password or broker |
| Discovery messages for Home Assistant | `device.add()` for each thing that it has |
| `publish()` | `device.set()` |
| The callback of `subscribe()` | A function that you give to `device.add()` |
| The client's `loop()` | `device.loop()` |

The library uses the radio itself, so the sketch can't use Wi-Fi at the same time.

## Get the library

**With PlatformIO**, the library is [in the registry](https://registry.platformio.org/libraries/shakogegia/espnow2mqtt). This is a complete `platformio.ini` for a new project:

```ini
[env:my-device]
platform = espressif32@9.0.0
board = esp32dev
framework = arduino
monitor_speed = 115200
lib_deps = shakogegia/espnow2mqtt@^0.46.0
```

Set `board` to [the name of yours](https://docs.platformio.org/en/latest/boards/index.html#espressif-32). Keep `shakogegia/` in front of the library, because another one has the same name. For an ESP8266, use `platform = espressif8266@4.2.1`.

**With the Arduino IDE**, install the newest **esp32** by Espressif in the **Boards Manager**, or **esp8266** for an ESP8266. Then download `espnow2mqtt-arduino-….zip` from [the latest release](https://github.com/shakogegia/espnow2mqtt/releases/latest) and add it with **Sketch > Include Library > Add .ZIP Library**. The examples are then under **File > Examples > espnow2mqtt**. This page's first device is there, too, as `first`.

## A first device

This one sends the temperature of its chip every 5 minutes and sleeps in between. It needs an ESP32 with nothing connected to it.

```cpp
#include <Arduino.h>
#include <e2m.h>

e2m::Esp32Device device({.name = "Sensor"});

void setup() {
  Serial.begin(115200);
  device.on_log([](const char* text) { Serial.println(text); });
  pinMode(BOOT_PIN, INPUT_PULLUP);

  uint8_t temperature = device.add({.key = "temperature",
                                    .name = "Temperature",
                                    .unit = "°C",
                                    .device_class = "temperature",
                                    .decimals = 1});
  device.begin();
  device.set(temperature, temperatureRead());

  // Press reset, let go, and hold BOOT for 2 seconds to pair it again
  if (device.wake_reason() == e2m::WakeReason::Reset) {
    delay(1000);
    if (digitalRead(BOOT_PIN) == LOW) device.pair();
  }
  device.sleep({.ms = 5 * 60 * 1000});
}

void loop() {
  device.loop();
  delay(1);
}
```

[Start pairing](pairing.md) in Home Assistant, hold the board close to the bridge, and install the sketch. The device looks for a bridge for a minute after it starts. If you were too late, press reset. **Sensor** then appears in Home Assistant with its temperature.

The serial monitor, at 115200 baud, shows how the pairing goes. If it stays empty, the USB connector goes straight to the chip. Then turn on **Tools > USB CDC On Boot** in the Arduino IDE, or add `build_flags = -DARDUINO_USB_MODE=1 -DARDUINO_USB_CDC_ON_BOOT=1` to `platformio.ini`.

[`device_driver.h`](../lib/espnow2mqtt/src/espnow2mqtt/device_driver.h) describes every function.

## Change a sketch that you have {#change}

This one sends the temperature from a BME280 to MQTT every minute:

```cpp
#include <Adafruit_BME280.h>
#include <PubSubClient.h>
#include <WiFi.h>

Adafruit_BME280 bme;
WiFiClient wifi;
PubSubClient mqtt(wifi);

void setup() {
  bme.begin(0x76);
  WiFi.begin("my network", "my password");
  while (WiFi.status() != WL_CONNECTED) delay(100);
  mqtt.setServer("192.168.1.10", 1883);
}

void loop() {
  while (!mqtt.connected() && !mqtt.connect("balcony", "user", "password")) delay(1000);
  mqtt.publish("balcony/temperature", String(bme.readTemperature()).c_str());
  delay(60000);
}
```

With the bridge, it looks like this. The sensor's own lines stay the same:

```cpp
#include <Adafruit_BME280.h>
#include <e2m.h>

Adafruit_BME280 bme;
e2m::Esp32Device device({.name = "Balcony", .stays_awake = true});
uint8_t temperature;
uint32_t sent_at = 0;

void setup() {
  bme.begin(0x76);
  temperature = device.add({.key = "temperature",
                            .name = "Temperature",
                            .unit = "°C",
                            .device_class = "temperature",
                            .decimals = 1});
  device.begin();
}

void loop() {
  device.loop();
  if (sent_at == 0 || millis() - sent_at >= 60000) {
    sent_at = millis();
    device.set(temperature, bme.readTemperature());
  }
}
```

- **No long `delay()`.** `device.loop()` has to run often, so the sketch looks at the time instead.
- **No topics and no YAML in Home Assistant.** The device appears there with its temperature after you [pair it](pairing.md).
- **On a battery,** leave out `stays_awake` and use `device.sleep()`, as in [the first device](#a-first-device) and in the example `climate`.

## Try the examples

[Examples](examples.md) has the ones for ESPHome too, and [Device types](types.md) lists what a device can be.

| Example | What it is |
|---|---|
| [`mains`](../examples/mains/src/main.cpp) | A device that is always on, with a sensor, a button and a switch |
| [`light`](../examples/light/src/main.cpp) | A light with brightness |
| [`climate`](../examples/climate/src/main.cpp) | Temperature, humidity and air pressure from a BME280, on a battery |
| [`battery`](../examples/battery/src/main.cpp) | A contact on a battery |
| [`remote`](../examples/remote/src/main.cpp) | A remote control with four buttons, on a battery |
| [`battery-esp8266`](../examples/battery-esp8266/src/main.cpp) | An ESP8266 on a battery |

The Arduino IDE has them in its menu. With PlatformIO, they use the library in the repo, so start from a copy of it.

### With PlatformIO {#copy-of-the-repo}

You need `git` and [PlatformIO](https://platformio.org/install/cli).

```
git clone https://github.com/shakogegia/espnow2mqtt.git
cd espnow2mqtt
pio run -d examples/battery -e esp32 -t upload -t monitor
```

This builds an example, flashes it and shows its log. For another chip, replace `esp32` with a name from the example's `platformio.ini`, such as `esp32-s3`. If the log stays empty, turn on the `build_flags` line in that file.

## Lights, covers and thermostats

A light, a cover, a valve, a lock, a fan, a robot or a thermostat has several values. List what yours can do as `attributes`, and set them together. [The protocol](protocol.md#attributes) has all of them.

```cpp
using namespace e2m;  // at the top, after the #include lines

light = device.add({.kind = EntityKind::Light, .key = "light", .name = "Light",
                    .attributes = {{Attr::Brightness}}},
                   [](const Value&) { show(device.attributes(light)); });
device.begin();
device.set(light, Attributes{{Attr::On, true}, {Attr::Brightness, 128}});
```

- `set()` changes only the attributes that you name. `device.attributes(light)` has all of them, with the command already in it.
- After a command, a light, a fan or a thermostat reports its new state by itself. A cover, a valve, a lock and a robot need time, so call `set()` when they start and when they are done.

New firmware comes over USB, or [over ESP-NOW](updates.md) if you add `updates`. On an ESP8266, that has [a risk](updates.md#esp8266).

## Notice that the bridge is gone

`device.connected()` says if the bridge answered the last packet, so a device can go on by itself while it doesn't. With `stays_awake`, it asks the bridge at least once a minute. The bridge also answers while Home Assistant or the MQTT broker is away.

## Tell the owner what is wrong {#warnings}

`device.warn("No answer from the sensor")` and `device.error(...)` send a line to [the page of the device](home-assistant.md#warnings) in Home Assistant, so nobody needs a cable to see it. A line has up to 120 bytes. It leaves with a packet that the device sends anyway, and a device that sleeps sends one more packet before it sleeps. The same line again says nothing new: a device that is always on repeats it after an hour at the earliest, and one that sleeps after a wake without it. So call it wherever the problem shows, also in every wake.

A device with `stays_awake` can also have a live log:

```cpp
e2m::Esp32Device device({.name = "Balcony", .stays_awake = true, .live_log = true});
```

It gets the switch **Live log**. While the switch is on, every line of `device.error()`, `device.warn()`, `device.info()` and `device.debug()` arrives on [the device's page](home-assistant.md#log), also the same line again and again. While it is off, `info()` and `debug()` cost nothing. The device turns the switch off after 10 minutes. More than about ten lines a second don't fit, and the log then says how many lines it left out.

## Wake pins

An Arduino device can sleep until one of several pins changes: `device.sleep({.pins = {...}})`. After the wake, `device.woke_on(pin, HIGH)` says if it was this pin, even if a short press is already over. [`examples/remote`](../examples/remote/src/main.cpp) is a remote control with four buttons.

A chip wakes when a pin reaches a level, not when it changes. So the library makes each pin wait for the level that it doesn't have now. Some chips can't combine all levels:

| | What the pins can wait for |
|---|---|
| ESP32-C2, C3, C5, C6, C61, S31 | Each pin has its own level, in any mix |
| ESP32-S2, ESP32-S3 | Any number of pins for one level, and one more pin for the other |
| ESP32 | Any number of pins for high, and one for low. Without any for high, two for low |

If the levels don't fit, the first pins in your list go first. The log names each pin that can't wake the chip this time, and the next sleep tries again. A sleep without a time limit then ends after a minute.

**Connect buttons between the pin and 3V3, with `Pull::Down`.** Then all of them wait for high, which every chip can do with any number. On the ESP32, GPIO 34 to 39 have no pull of their own, so they need a resistor.

The ESP32-C2 keeps nothing in memory while it sleeps. There, `woke_on()` compares with the level that the pin has after the start, so it can miss a short press.

An ESP8266 can't wake from a pin at all, only after a time or from its RST pin.

Pass the level that you reported as `WakePin::reported`. Then a change between your reading and the sleep wakes the device at once.
