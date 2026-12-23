---
layout: landing
sidebar: false
title: Battery-powered ESP32 devices in Home Assistant
titleTemplate: espnow2mqtt
---

::: code-group

```cpp [Arduino]
#include <Arduino.h>
#include "espnow2mqtt/esp32_device.h"

e2m::Esp32Device device({.name = "Sensor"});

void setup() {
  uint8_t temperature = device.add({
      .key = "temperature",
      .name = "Temperature",
      .unit = "°C",
  });
  device.begin();
  device.set(temperature, temperatureRead());
  device.sleep({.ms = 5 * 60 * 1000});
}

void loop() {
  device.loop();
  delay(1);
}
```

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

:::
