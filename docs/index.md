---
layout: home
title: espnow2mqtt
titleTemplate: ESP-NOW to MQTT bridge for Home Assistant
pageClass: home
hero:
  name: espnow2mqtt
  text: ESP-NOW to MQTT bridge for Home Assistant
  tagline: A bridge, also called a gateway, for sensors, switches and lights on an ESP32 or ESP8266. They don't join your Wi-Fi, so they can run on a battery.
  actions:
    - theme: brand
      text: Get started
      link: /flash
    - theme: alt
      text: What you can connect
      link: /devices#what-a-device-can-be
---

<picture>
  <source media="(max-width: 600px) and (prefers-color-scheme: dark)" srcset="./images/overview-narrow-dark.svg">
  <source media="(max-width: 600px)" srcset="./images/overview-narrow-light.svg">
  <source media="(prefers-color-scheme: dark)" srcset="./images/overview-dark.svg">
  <img src="./images/overview-light.svg" alt="Sensors send readings to the bridge over ESP-NOW, and the bridge passes them on to Home Assistant over MQTT. A lamp that you switch in Home Assistant gets its command the other way.">
</picture>

## Get started

You need two boards, a computer with Chrome, Edge or Firefox, and Home Assistant with an MQTT broker. The bridge has to be [an ESP32 with Wi-Fi](boards.md).

<div class="cards steps">

1. **[Install the bridge](flash.md)**

   Connect the board over USB and press a button on the page. It asks for your Wi-Fi.

2. **[Add it to Home Assistant](flash.md#_3-add-it-to-home-assistant)**

   Home Assistant finds the bridge by itself after you install the integration.

3. **[Pair a device](flash.md#test-device)**

   Try it with the test device on a second board. There is nothing to wire.

</div>

The bridge can also [plug into your Home Assistant computer](usb.md), without Wi-Fi. Do you use ESPHome? You can also [build the bridge there](install.md).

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

For temperature, light and doors, there is a [ready sensor](sensor.md) to install from the browser. One device can also be several of these at once. [Make a device](devices.md) has examples for ESPHome and Arduino.

## In Home Assistant

<div class="beside">

A device tells the bridge what it has, and it shows up in Home Assistant by itself. [The ESP-NOW page](home-assistant.md) shows the signal and battery of each device, and pairs new ones.

_The picture shows a simulated bridge and made-up devices._

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-dark.webp">
  <img width="560" src="./images/page-light.webp" alt="The ESP-NOW page in Home Assistant. It shows a device with a low battery, the bridge, and five devices with their signal, packet loss and battery.">
</picture>

</div>

## Good to know

<div class="cards">

- **[Commands wait for sleeping devices](design.md#delivery)**

  The bridge keeps a command until the device wakes.

- **[Every device has its own key](design.md#security)**

  Packets are encrypted, and replayed ones are refused.

- **[Updates without a cable](updates.md)**

  An ESP32 device can get new firmware through the bridge.

- **[More range](range.md)**

  A device on mains power can pass on the packets of devices that are too far away.

- **[Devices can control your home](actions.md)**

  They can run the Home Assistant actions that you allow, and read states. A button can control a light even [without Home Assistant](actions.md#without-home-assistant).

- **[A case to print](enclosure.md)**

  For the bridge, in sizes for several boards.

</div>

## License and warranty

espnow2mqtt is free and comes as it is, without any warranty, so you use it at your own risk. The [license](../LICENSE) has the exact terms. Don't rely on it alone where a failure could hurt someone or cause damage, such as with locks, heating or relays that switch mains power.

[Apache License 2.0](../LICENSE). Firmware built with ESPHome falls under the GPL-3.0 as a whole. Not affiliated with Home Assistant, ESPHome or Espressif.
