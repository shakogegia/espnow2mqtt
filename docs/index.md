---
title: espnow2mqtt
titleTemplate: ESP-NOW to MQTT bridge for Home Assistant
aside: false
pageClass: home
editLink: false
---

# espnow2mqtt

An ESP32 bridge between ESP-NOW devices and Home Assistant. Devices send short encrypted packets without joining Wi-Fi, so they can run on a battery and sleep between reports. The bridge passes them on over MQTT.

<PacketFlow />

**In development.** The code passes its tests and simulations, but it hasn't run on real boards yet, and nobody else has reviewed the security design.

## Get started

You need two ESP32 boards with Wi-Fi, Home Assistant with an MQTT broker, and ESPHome.

1. [Flash the bridge](install.md#_1-flash-the-bridge) from ESPHome.
2. [Flash a device](install.md#_2-add-a-first-device) with a short example config.
3. Turn on **Pair new devices** in Home Assistant and hold the device near the bridge. It appears by itself.

## What it does

- **Sensors, switches, buttons and more.** A device tells the bridge which entities it has, and they show up in Home Assistant. You don't change the bridge to add a device.
- **Commands to sleeping devices.** The bridge keeps a command until the device wakes.
- **Actions and states.** A device can run Home Assistant actions that you allowed, and read the states of other entities.
- **Encryption.** Each device gets its own key when it pairs. Replayed packets are refused.

## Example

A device that sends its chip temperature every 10 minutes and sleeps in between. The complete files are in the [examples](../examples).

::: code-group

```yaml [ESPHome]
espnow2mqtt_device:
  sleep_when_delivered: true
  sensors: [chip_temperature]

deep_sleep:
  run_duration: 20s
  sleep_duration: 10min

sensor:
  - platform: internal_temperature
    id: chip_temperature
    name: Chip temperature
    update_interval: 100ms
```

```cpp [Arduino]
#include <Arduino.h>
#include "espnow2mqtt/esp32_device.h"

e2m::Esp32Device device({.name = "Sensor"});

void setup() {
  uint8_t temperature = device.add({
      .key = "temperature",
      .name = "Chip temperature",
      .unit = "°C",
  });
  device.begin();
  device.set(temperature, temperatureRead());
  device.sleep({.ms = 10 * 60 * 1000});
}

void loop() {
  device.loop();
  delay(1);
}
```

:::

[Make a device](devices.md) explains both ways.

## License

[Apache License 2.0](../LICENSE). Firmware built with ESPHome falls under the GPL-3.0 as a whole. Not affiliated with Home Assistant, ESPHome or Espressif.
