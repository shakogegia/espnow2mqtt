---
title: espnow2mqtt
titleTemplate: ESP-NOW to MQTT bridge for Home Assistant
aside: false
pageClass: home
editLink: false
---

# espnow2mqtt

An ESP32 bridge between ESP-NOW devices and Home Assistant. Devices send short encrypted packets without joining Wi-Fi, so they can run on a battery and sleep between reports. The bridge passes them on over MQTT.

<picture>
  <source media="(max-width: 600px) and (prefers-color-scheme: dark)" srcset="./images/overview-narrow-dark.svg">
  <source media="(max-width: 600px)" srcset="./images/overview-narrow-light.svg">
  <source media="(prefers-color-scheme: dark)" srcset="./images/overview-dark.svg">
  <img src="./images/overview-light.svg" alt="Sensors send readings to the bridge over ESP-NOW, and the bridge passes them on to Home Assistant over MQTT. A lamp that you switch in Home Assistant gets its command the other way.">
</picture>

## Get started

You need two ESP32 boards with Wi-Fi, a computer with Chrome or Edge, and Home Assistant with an MQTT broker.

1. [Install the bridge from your browser](flash.md). It asks for your Wi-Fi.
2. Add it to Home Assistant.
3. Install the test device on the second board, and pair it.

Do you use ESPHome? You can also [build the bridge there](install.md).

## What it does

- **Sensors, switches, buttons and more.** A device tells the bridge which entities it has, and they show up in Home Assistant. You don't change the bridge to add a device.
- **Commands to sleeping devices.** The bridge keeps a command until the device wakes.
- **Actions and states.** A device can run Home Assistant actions that you allowed, and read the states of other entities.
- **Updates without a cable.** An ESP32 device can get new firmware through the bridge, if you signed it.
- **Encryption.** Each device gets its own key when it pairs. Replayed packets are refused.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-dark.webp">
  <img width="480" src="./images/page-light.webp" alt="The ESP-NOW page in Home Assistant. It shows a device with a low battery, the bridge, and five devices with their signal, packet loss and battery.">
</picture>

_The ESP-NOW page in Home Assistant, with a simulated bridge and made-up devices._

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

## License and warranty

espnow2mqtt is free and comes as it is, without any warranty, so you use it at your own risk. The [license](../LICENSE) has the exact terms. Don't rely on it alone where a failure could hurt someone or cause damage, such as with locks, heating or relays that switch mains power.

[Apache License 2.0](../LICENSE). Firmware built with ESPHome falls under the GPL-3.0 as a whole. Not affiliated with Home Assistant, ESPHome or Espressif.
