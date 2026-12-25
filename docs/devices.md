# Make a device

A device needs an ESP32 with Wi-Fi or an [ESP8266](#esp8266). It never joins your Wi-Fi network. You can write one in ESPHome or with the Arduino library.

| | ESPHome YAML | Arduino or ESP-IDF |
|---|---|---|
| Good for | Anything that ESPHome has a component for | Batteries, custom code |
| Examples | [See below](#what-a-device-can-be) | [`mains`](../examples/mains/src/main.cpp), [`light`](../examples/light/src/main.cpp), [`battery`](../examples/battery/src/main.cpp), [`remote`](../examples/remote/src/main.cpp) |

ESPHome starts more slowly than a small sketch, so a device that wakes often gets less battery life with it.

Whatever you give the device shows up in Home Assistant by itself. This is a panel with a switch, a number, a list and a button:

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-device-dark.webp">
  <img width="420" src="./images/page-device-light.webp" alt="The values and controls of the panel: LED on, brightness 60, mode comfort, and a restart button.">
</picture>

## What a device can be

A device can have any mix of these. Each example is a complete ESPHome config to start from.

| Device | In Home Assistant | ESPHome list | Example |
|---|---|---|---|
| Temperature, humidity and any other measurement | Sensor | `sensors` | [`climate-sensor.yaml`](../examples/esphome/climate-sensor.yaml) on a battery, [`sensor.yaml`](../examples/esphome/sensor.yaml) |
| Motion sensor | Binary sensor | `binary_sensors` | [`motion.yaml`](../examples/esphome/motion.yaml), on a battery |
| Door or window contact | Binary sensor | `binary_sensors` | [`battery.yaml`](../examples/esphome/battery.yaml), on a battery |
| Water leak sensor | Binary sensor | `binary_sensors` | [`leak.yaml`](../examples/esphome/leak.yaml), on a battery |
| Button or remote control | Event | `events` | [`sensor.yaml`](../examples/esphome/sensor.yaml), and [`remote`](../examples/remote/src/main.cpp) in Arduino, on a battery |
| Relay, plug | Switch | `switches` | [`sensor.yaml`](../examples/esphome/sensor.yaml) |
| Light, LED strip | Light with brightness, color, white, effects and transitions | `lights` | [`light.yaml`](../examples/esphome/light.yaml) |
| Blind, curtain, garage door | Cover with position and tilt | `covers` | [`cover.yaml`](../examples/esphome/cover.yaml) |
| Water or gas valve | Valve with position | `valves` | |
| Door lock, electric strike | Lock | `locks` | [`lock.yaml`](../examples/esphome/lock.yaml) |
| Fan | Fan with speed, oscillation, direction and presets | `fans` | [`fan.yaml`](../examples/esphome/fan.yaml) |
| Thermostat, air conditioner | Climate with modes, target temperatures, fan, swing and presets | `climates` | [`thermostat.yaml`](../examples/esphome/thermostat.yaml) |
| Setting, text to show, action | Number, select, text, button | `numbers`, `selects`, `texts`, `buttons` | [`sensor.yaml`](../examples/esphome/sensor.yaml) |
| Any text that the device reports | Sensor | `text_sensors` | |

Not every light, blind or thermostat can do everything in the table. Home Assistant shows only what the device says it can do.

Lights, covers, valves, locks, fans, thermostats and texts need a bridge with the same version as the device, or a newer one. An older bridge pairs such a device but can't show its entities, and **Last pairing result** says so. Update the bridge first.

A light, a blind or a lock should listen all the time, so give it mains power. On a battery, it would do what you ask only when it next wakes.

## ESPHome

[Install with ESPHome](install.md#_2-add-a-first-device) has a complete config to start from, and you can paste the examples above into ESPHome as they are.

Write a normal ESPHome config without `wifi`, `api`, `ota` and `mqtt`, and list the entities that Home Assistant should see. Names, units and icons come from the entities themselves.

```yaml
espnow2mqtt_device:
  pairing_code: !secret pairing_code   # optional, 16 random characters or more
  expire_after: 30min                  # optional
  sensors: [temperature]
  switches: [relay]
  watch:
    - entity_id: light.desk
      on_value:
        - logger.log: "The light has changed"
```

- [The table](#what-a-device-can-be) has all the lists. A device can have 64 entities, and each thing that a light, a cover, a fan or a thermostat can do counts as one more.
- A few details of ESPHome don't reach Home Assistant: the separate brightness of a color and of a white light that are on together, the target humidity of a thermostat, and everything after the first 63 bytes of a text.
- The action `espnow2mqtt_device.call` runs a Home Assistant action, and `espnow2mqtt_device.pair` starts pairing.
- `sleep_when_delivered: true` goes to deep sleep as soon as every sensor has a value and everything is delivered. It needs ESPHome's `deep_sleep` with a `run_duration`.
- There is no `ota`. New firmware comes over USB, or [through the bridge](updates.md) if you add `updates`.

## Arduino

The library is [in the PlatformIO registry](https://registry.platformio.org/libraries/shakogegia/espnow2mqtt). Add it to your project's `platformio.ini`:

```ini
lib_deps = shakogegia/espnow2mqtt@^0.6.0
```

Keep `shakogegia/` in front, because another library has the same name. The automatic checks build it with `platform = espressif32@8.0.0` and `espressif8266@4.2.1`. For the Arduino IDE, download `espnow2mqtt-arduino-….zip` from [the latest release](https://github.com/shakogegia/espnow2mqtt/releases/latest) and add it with **Sketch > Include Library > Add .ZIP Library**.

To try the examples, start from a copy of the repo, because they use the library in it. See [From the command line](install.md#from-the-command-line). Then flash an example with `pio run -d examples/battery -e esp32 -t upload -t monitor`. For another chip, replace `esp32` with a name from the example's `platformio.ini`, such as `esp32-s3`.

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
- [Several pins](boards.md#wake-pins) can wake the device, for example the buttons of a remote control.
- New firmware comes over USB, or [through the bridge](updates.md) if you add `updates`.

## ESP8266

Read about [its limits](boards.md#esp8266) first, above all for a battery.

| | Mains power | Battery |
|---|---|---|
| ESPHome | [`esp8266.yaml`](../examples/esphome/esp8266.yaml) | [`esp8266-battery.yaml`](../examples/esphome/esp8266-battery.yaml) |
| Arduino | [`mains`](../examples/mains/src/main.cpp) and [`light`](../examples/light/src/main.cpp) with `-e d1_mini`, `nodemcuv2` or `esp01_1m` | [`battery-esp8266`](../examples/battery-esp8266/src/main.cpp) with `-e d1_mini` or `nodemcuv2` |

In Arduino, include `espnow2mqtt/esp8266_device.h` and use `Esp8266Device`. For a sketch that runs on both chips, include `espnow2mqtt/esp_device.h` and use `EspDevice`. A sketch can't use the EEPROM library at the same time.

If the board was the [test device](flash.md#test-device) before, press **Forget device** on its page before you install your own firmware. Most boards then keep their key in another place, so the new firmware doesn't find it, and the bridge refuses to pair a device that it still has.

## Extend the range

A device that is too far from the bridge can reach it through a relay. Any device on mains power can be a relay besides its own work, for example a smart plug halfway. Relays have run only in simulations so far.

| ESPHome | Arduino |
|---|---|
| `relay: true` under `espnow2mqtt_device` | `.stays_awake = true, .relay = true` in the options |

1. Turn the option on in a device that never sleeps, and flash it.
2. Pair the relay and the far device next to the bridge. Pairing doesn't work through a relay.
3. Put the relay where it still reaches the bridge, and the far device where it reaches the relay.

There is nothing to choose: a device uses a relay only when the bridge doesn't answer, and any relay in range that is paired with the same bridge will do. **Connected through** on the device's page shows the relay's name, or `Bridge`. **Signal strength** is then that of the relay.

- The far device needs no new firmware. With version 0.4.0 or later it is awake for a shorter time, because it remembers that it needs a relay.
- Up to two relays in a row work.
- With several bridges, a relay helps the devices of its own bridge. Pair both with the same one.
- Commands, states and [updates](updates.md) work through a relay too, but updates take longer.
- Without the relay, the devices behind it can't reach the bridge. [A second bridge](install.md#add-another-bridge) is the better choice for a place with Wi-Fi and many devices.

## How a battery device works

1. A timer or a pin wakes it.
2. It sends its new values. The bridge answers and passes them on to Home Assistant.
3. If a command is waiting, the device gets it now.
4. It sleeps again.

If no answer comes, it sends again, and then looks for the bridge on other Wi-Fi channels.

## Rules for both

- **Keys.** The key identifies an entity in Home Assistant. In ESPHome it is the entity's `id`, unless you set `key`. A new `name` keeps the entity. A new key makes a new one.
- **Pairing.** A device without a bridge looks for one by itself. On mains power it does so until it finds one. On a battery it looks for a minute after a reset, not after a wake. An ESP8266 on a battery needs the power off and on instead of a reset.
- **Pairing again.** After **Forget device**, a device deletes its key when it next sends something, and looks for a bridge like a new one. On a battery it looks when the power comes on, as above. Turn on **Pair new devices** to let it in. A bridge refuses a device that it has already, so if yours lost its key, press **Forget device** first. To move a device to another bridge, start pairing on the device: `espnow2mqtt_device.pair` in ESPHome, `device.pair()` in Arduino. Give every device a way to do that, such as a button. The examples use the BOOT or FLASH button. [Pair a device again](troubleshooting.md#pair-a-device-again) says how to press it.
- **Commands.** After a command, the device reports the state that the entity really has. A sleeping device gets its commands when it next wakes. A command that waits longer than the expiry time, or 1 hour without one, is dropped. For a lock, a garage door or a gate, and for every device that is always on, it is dropped after a minute. Settings, which are entities with the category `config`, wait for as long as it takes.
- **Power loss.** A power loss can drop an event or a command, but never repeats one.
- **Wake pin.** In Arduino, pass the level that you reported as `WakePin::reported`. Then a change between your reading and the sleep wakes the device at once.
- **Expiry.** With an expiry time, sensors become unavailable when reports stop. Set it to at least two or three times the report interval.
