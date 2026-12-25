# Make a device

A device needs an ESP32 with Wi-Fi or an [ESP8266](#esp8266). It never joins your Wi-Fi network. You can write one in ESPHome or with the Arduino library.

| | ESPHome YAML | Arduino or ESP-IDF |
|---|---|---|
| Good for | Anything that ESPHome has a component for | Batteries, custom code |
| Examples | [`sensor.yaml`](../examples/esphome/sensor.yaml), [`battery.yaml`](../examples/esphome/battery.yaml) | [`mains`](../examples/mains/src/main.cpp), [`battery`](../examples/battery/src/main.cpp), [`remote`](../examples/remote/src/main.cpp) |

ESPHome starts more slowly than a small sketch, so a device that wakes often gets less battery life with it.

## ESPHome

[Install with ESPHome](install.md#_2-add-a-first-device) has a complete config to start from, and you can paste the two examples above into ESPHome as they are.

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

- The lists are `sensors`, `binary_sensors`, `text_sensors`, `events`, `switches`, `numbers`, `selects` and `buttons`.
- The action `espnow2mqtt_device.call` runs a Home Assistant action, and `espnow2mqtt_device.pair` starts pairing.
- `sleep_when_delivered: true` goes to deep sleep as soon as every sensor has a value and everything is delivered. It needs ESPHome's `deep_sleep` with a `run_duration`.
- There is no `ota`. New firmware comes over USB, or [through the bridge](updates.md) if you add `updates`.

## Arduino

Start from a copy of the repo, because the examples use the library in it. See [From the command line](install.md#from-the-command-line). Then flash an example with `pio run -d examples/battery -e esp32 -t upload -t monitor`. For another chip, replace `esp32` with a name from the example's `platformio.ini`, such as `esp32-s3`.

```cpp
#include <Arduino.h>
#include "espnow2mqtt/esp32_device.h"

e2m::Esp32Device device({.name = "Sensor"});

void setup() {
  uint8_t temperature = device.add({.key = "temperature", .name = "Temperature", .unit = "°C"});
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

- [Several pins](boards.md#wake-pins) can wake the device, for example the buttons of a remote control.
- New firmware comes over USB, or [through the bridge](updates.md) if you add `updates`.

## ESP8266

Read about [its limits](boards.md#esp8266) first, above all for a battery.

| | Mains power | Battery |
|---|---|---|
| ESPHome | [`esp8266.yaml`](../examples/esphome/esp8266.yaml) | [`esp8266-battery.yaml`](../examples/esphome/esp8266-battery.yaml) |
| Arduino | [`mains`](../examples/mains/src/main.cpp) with `-e d1_mini`, `nodemcuv2` or `esp01_1m` | [`battery-esp8266`](../examples/battery-esp8266/src/main.cpp) with `-e d1_mini` or `nodemcuv2` |

In Arduino, include `espnow2mqtt/esp8266_device.h` and use `Esp8266Device`. For a sketch that runs on both chips, include `espnow2mqtt/esp_device.h` and use `EspDevice`. A sketch can't use the EEPROM library at the same time.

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
- **Pairing again.** After **Forget device**, a device deletes its key when it next sends something, and looks for a bridge like a new one. On a battery it looks after a reset. Turn on **Pair new devices** to let it in. To move a device to another bridge, start pairing on the device: `espnow2mqtt_device.pair` in ESPHome, `device.pair()` in Arduino. Give every device a way to do that, such as a button. The examples use BOOT, and the comment at the top of each one says when to press it.
- **Commands.** After a command, the device reports the state that the entity really has. A sleeping device gets its commands when it next wakes. A command that waits longer than the expiry time, or 1 hour without one, is dropped. Settings, which are entities with the category `config`, wait for as long as it takes.
- **Power loss.** A power loss can drop an event or a command, but never repeats one.
- **Wake pin.** In Arduino, pass the level that you reported as `WakePin::reported`. Then a change between your reading and the sleep wakes the device at once.
- **Expiry.** With an expiry time, sensors become unavailable when reports stop. Set it to at least two or three times the report interval.
