---
layout: home
title: espnow2mqtt
titleTemplate: ESP-NOW to MQTT bridge for Home Assistant
pageClass: home
hero:
  name: espnow2mqtt
  text: ESP-NOW to MQTT bridge for Home Assistant
  tagline: A bridge, also called a gateway, for sensors, switches and lights on an ESP32 or ESP8266. They don't join your Wi-Fi, so they can run on a battery. Relays extend the range, and ESP32 devices even get their updates over ESP-NOW.
  actions:
    - theme: brand
      text: Get started
      link: /start
    - theme: alt
      text: What you can connect
      link: /examples
---

<picture>
  <source media="(max-width: 600px) and (prefers-color-scheme: dark)" srcset="./images/overview-narrow-dark.svg">
  <source media="(max-width: 600px)" srcset="./images/overview-narrow-light.svg">
  <source media="(prefers-color-scheme: dark)" srcset="./images/overview-dark.svg">
  <img src="./images/overview-light.svg" alt="Sensors send readings to the bridge over ESP-NOW, and the bridge passes them on to Home Assistant over MQTT. A lamp that you switch in Home Assistant gets its command the other way.">
</picture>

**ESP-NOW** is a radio link that ESP32 and ESP8266 boards have built in. They use it to talk to each other directly, without a router. **MQTT** is how the bridge passes the messages on to Home Assistant.

## What makes it useful

<div class="cards">

- **[No Wi-Fi on your devices](battery.md)**

  They talk only to the bridge. One on a battery wakes, sends and sleeps again, and doesn't wait for a router.

- **[Nothing to set up for each device](types.md)**

  A device tells the bridge what it has, and Home Assistant shows it. You write no MQTT topics and never flash the bridge again for a new device.

- **[Relays extend the range](relay.md)**

  A device that is too far away goes through another one on mains power, and finds it by itself. It is a bit like a mesh.

- **[Updates over ESP-NOW (OTA)](updates.md)**

  Drop new firmware on an ESP32 device in Home Assistant, and the bridge sends it over ESP-NOW. No cable, and no Wi-Fi on the device.

- **[It works in both directions](actions.md)**

  You control devices, and a sleeping one gets the command when it wakes. A button can run the actions that you allow, or switch a light without Home Assistant.

- **[Keys and a backup](backup.md#backup-of-the-bridge)**

  Every device has its own key, and all packets are encrypted. If the bridge breaks, a new board takes over your devices from the backup.

</div>

## How to start

You need two boards, a computer with Chrome, Edge or Firefox, and Home Assistant with [MQTT](start.md#mqtt). [Getting started](start.md) goes through it in order. There is also [a case to print](enclosure.md) for the bridge.

<div class="cards steps">

1. **[Install the bridge](bridges.md)**

   Connect the board and press a button on the page. It asks for your Wi-Fi.

2. **[Add it to Home Assistant](integration.md)**

   Home Assistant finds the bridge by itself after you install the integration.

3. **[Try a device](test-device.md)**

   Put the test device on a second board and pair it. There is nothing to wire.

</div>

## What you can connect

Almost anything that you can wire to a board. If ESPHome or an Arduino library supports it, it can be a device. A few examples:

<div class="cards things">

- <img src="./images/parts/thermo.webp" alt="" width="96"> Temperature
- <img src="./images/parts/sensor.webp" alt="" width="96"> Doors
- <img src="./images/parts/motion.webp" alt="" width="96"> Motion
- <img src="./images/parts/plant.webp" alt="" width="96"> Plants
- <img src="./images/parts/remote.webp" alt="" width="96"> Buttons
- <img src="./images/parts/lampon.webp" alt="" width="96"> Lights
- <img src="./images/parts/plug.webp" alt="" width="96"> Plugs
- <img src="./images/parts/blind.webp" alt="" width="96"> Blinds
- <img src="./images/parts/fan.webp" alt="" width="96"> Fans
- <img src="./images/parts/thermostat.webp" alt="" width="96"> Thermostats
- <img src="./images/parts/lock.webp" alt="" width="96"> Locks
- <img src="./images/parts/board.webp" alt="" width="96"> Your own idea

</div>

For temperature, light and doors, there is a [ready-made sensor](sensor.md) to install from the browser. One device can also be several of these at once. [Examples](examples.md) has the configs to copy, for ESPHome and Arduino.

## In Home Assistant

<div class="beside">

[The ESP-NOW page](home-assistant.md) is the place for the bridge and its devices. It pairs new ones, shows the signal and battery of each one, and says what needs attention, such as an empty battery.

_The pictures show a simulated bridge and made-up devices._

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-dark.webp">
  <img width="560" src="./images/page-light.webp" alt="The ESP-NOW page in Home Assistant. It shows a device with a low battery, the bridge, and five devices with their signal, packet loss and battery.">
</picture>

</div>

<div class="beside">

It also shows how each device reaches the bridge. Here, the garden sensor is too far away and goes through the desk panel.

There is nothing to choose. [Relays](relay.md) are found by themselves.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-connections-dark.webp">
  <img width="560" src="./images/page-connections-light.webp" alt="The connections: four devices reach the bridge directly, and the garden sensor reaches it through the desk panel.">
</picture>

</div>

## The story behind it

Why build another bridge? [Connecting ESP32 Devices to Home Assistant with ESP-NOW](https://gegia.dev/espnow2mqtt) is an article by the author about how the project came together.

## License and warranty

espnow2mqtt is free and comes as it is, without any warranty, so you use it at your own risk. The [license](../LICENSE) has the exact terms. Don't rely on it alone where a failure could hurt someone or cause damage, such as with locks, heating or relays that switch mains power.

[Apache License 2.0](../LICENSE). Firmware built with ESPHome falls under the GPL-3.0 as a whole. Not affiliated with Home Assistant, ESPHome or Espressif.
