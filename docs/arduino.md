# Make a device with Arduino

The Arduino library starts faster than ESPHome, so it suits batteries and your own code. It also works in ESP-IDF projects. [Make a device](devices.md) lists what a device can be.

## Get the library

The library is [in the PlatformIO registry](https://registry.platformio.org/libraries/shakogegia/espnow2mqtt). Add it to your project's `platformio.ini`:

```ini
lib_deps = shakogegia/espnow2mqtt@^0.10.0
```

Keep `shakogegia/` in front, because another library has the same name. The automatic checks build it with `platform = espressif32@8.0.0` and `espressif8266@4.2.1`. For the Arduino IDE, download `espnow2mqtt-arduino-….zip` from [the latest release](https://github.com/shakogegia/espnow2mqtt/releases/latest) and add it with **Sketch > Include Library > Add .ZIP Library**.

## A first device

This one sends a temperature every 5 minutes and sleeps in between.

```cpp
#include <Arduino.h>
#include "espnow2mqtt/esp32_device.h"

e2m::Esp32Device device({.name = "Sensor"});

void setup() {
  uint8_t temperature = device.add({.key = "temperature", .name = "Temperature", .unit = "°C", .decimals = 1});
  device.begin();
  device.set(temperature, temperatureRead());
  device.sleep({.ms = 5 * 60 * 1000});
}

void loop() {
  device.loop();
  delay(1);
}
```

[`device_driver.h`](../lib/espnow2mqtt/src/espnow2mqtt/device_driver.h) describes every function.

Then [pair it](pairing.md) with the bridge.

## Try the examples

| Example | What it is |
|---|---|
| [`mains`](../examples/mains/src/main.cpp) | A device that is always on, with a sensor, a button and a switch |
| [`light`](../examples/light/src/main.cpp) | A light with brightness |
| [`battery`](../examples/battery/src/main.cpp) | A contact on a battery |
| [`remote`](../examples/remote/src/main.cpp) | A remote control with four buttons, on a battery |
| [`battery-esp8266`](../examples/battery-esp8266/src/main.cpp) | An ESP8266 on a battery |

The examples use the library in the repo, so start from a copy of it. See [From the command line](install.md#from-the-command-line). Then flash an example with `pio run -d examples/battery -e esp32 -t upload -t monitor`. For another chip, replace `esp32` with a name from the example's `platformio.ini`, such as `esp32-s3`.

## Lights, covers and thermostats

A light, a cover, a valve, a lock, a fan or a thermostat has several values. List what yours can do as `attributes`, and set them together. [The protocol](protocol.md#attributes) has all of them.

```cpp
light = device.add({.kind = EntityKind::Light, .key = "light", .name = "Light",
                    .attributes = {{Attr::Brightness}}},
                   [](const Value&) { show(device.attributes(light)); });
device.begin();
device.set(light, Attributes{{Attr::On, true}, {Attr::Brightness, 128}});
```

- `set()` changes only the attributes that you name. `device.attributes(light)` has all of them, with the command already in it.
- After a command, a light, a fan or a thermostat reports its new state by itself. A cover, a valve and a lock need time, so call `set()` when they start and when they are done.

New firmware comes over USB, or [from the ESP-NOW page](updates.md) if you add `updates`.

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
