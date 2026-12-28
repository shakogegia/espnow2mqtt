---
layout: home
title: espnow2mqtt
titleTemplate: ESP-NOW to MQTT bridge for Home Assistant
pageClass: home
hero:
  name: espnow2mqtt
  text: ESP-NOW to MQTT bridge for Home Assistant
  tagline: Connect your own ESP32 and ESP8266 devices to Home Assistant through one bridge, also called a gateway. The devices don't join your Wi-Fi, so they can run on a battery. You write them with ESPHome or Arduino, as you do now.
  actions:
    - theme: brand
      text: Get started
      link: /start
    - theme: alt
      text: Connect your devices
      link: /esphome
---

<picture>
  <source media="(max-width: 600px) and (prefers-color-scheme: dark)" srcset="./images/overview-narrow-dark.svg">
  <source media="(max-width: 600px)" srcset="./images/overview-narrow-light.svg">
  <source media="(prefers-color-scheme: dark)" srcset="./images/overview-dark.svg">
  <img src="./images/overview-light.svg" alt="Sensors send readings to the bridge over ESP-NOW, and the bridge passes them on to Home Assistant over MQTT. A lamp that you switch in Home Assistant gets its command the other way.">
</picture>

**ESP-NOW** is a radio link that ESP32 and ESP8266 boards have built in. They use it to talk to each other directly, without a router. **MQTT** is how the bridge passes the messages on to Home Assistant.

**Is it for you?** Yes, if you build your own devices with ESP32 or ESP8266 boards, and want them on a battery or off your Wi-Fi. Each device needs this project's code, which you add in ESPHome or Arduino. So it doesn't work with ready-made products, unless you can install your own firmware on them. A device that sends a lot of data, such as video, is better on Wi-Fi. [Common questions](faq.md) has more.

## What makes it useful

<div class="cards">

- **[No Wi-Fi on your devices](battery.md)**

  They talk only to the bridge. One on a battery wakes, sends and sleeps again, and doesn't wait for a router.

- **[One bridge for all of them](types.md)**

  A device tells the bridge what it has, and Home Assistant shows it. You write no MQTT topics and never flash the bridge again for a new device. One bridge has room for [up to 64](boards.md#limits-of-one-bridge).

- **[Relays extend the range](relay.md)**

  A device that is too far away goes through another one on mains power, and finds it by itself. It is a bit like a mesh. If you want, you choose the way.

- **[Find a good place](range.md#place)**

  Carry a device around, and see on your phone how well the bridge hears it at each place. It can beep too, higher with a better signal.

- **[Updates over ESP-NOW (OTA)](updates.md)**

  Change a device in ESPHome, and press a button in Home Assistant. The bridge sends the new firmware over ESP-NOW, without a cable or Wi-Fi. On an ESP8266, that has [a risk](updates.md#esp8266).

- **[It works in both directions](actions.md)**

  You control devices, and a sleeping one gets the command when it wakes. A device can run the actions that you allow.

- **[Without Home Assistant too](direct-control.md)**

  A button or a sensor can control a light through the bridge alone, so it also works while Home Assistant restarts.

- **[Your ESPHome config stays](convert.md)**

  Paste the config of a device on Wi-Fi, and you get the one for the bridge. Your sensors, automations and comments stay.

- **[Keys and a backup](backup.md#backup-of-the-bridge)**

  Every device has its own key, and all packets are encrypted. If the bridge breaks, a new board takes over your devices from the backup.

</div>

## Connect your own devices

Do you have a device in ESPHome? Replace its Wi-Fi part with these lines, and keep your sensors, switches and automations:

```diff
-wifi:
-  ssid: !secret wifi_ssid
-  password: !secret wifi_password
-api:
-ota:
-  - platform: esphome
+external_components:
+  - source: github://shakogegia/espnow2mqtt@stable
+    refresh: 0s
+    components: [espnow2mqtt_device]
+espnow2mqtt_device:

 sensor:
   - platform: sht3xd
     temperature:
       name: Temperature
```

[Convert an existing config](convert.md) does it for you in the browser. Install it, [pair it](pairing.md) once, and it is in Home Assistant. [Connect an ESPHome device](esphome.md) has all the steps. For your own code, there is [a library for Arduino](arduino.md).

Sensors, switches, lights, blinds and thermostats all work, and so does [much more](types.md). The [examples](examples.md) show how.

## How to start

You need an ESP32 with Wi-Fi for the bridge, a second ESP32 or an ESP8266 to connect, a computer with Chrome, Edge or Firefox, and Home Assistant with [MQTT](start.md#mqtt). [Getting started](start.md) goes through it in order. There is also [a case to print](enclosure.md) for the bridge.

<div class="cards steps">

1. **[Install the bridge](bridges.md)**

   Connect the board and press a button on the page. The bridge can use your Wi-Fi, a USB cable or a network cable.

2. **[Add it to Home Assistant](integration.md)**

   Home Assistant finds the bridge by itself after you install the integration.

3. **[Connect your devices](esphome.md)**

   Change their config and [pair](pairing.md) them. To try the bridge first, there is a [test device](test-device.md).

</div>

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

Devices find a [relay](relay.md) by themselves. You can also [choose the way](relay.md#choose) of a device.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-connections-dark.webp">
  <img width="560" src="./images/page-connections-light.webp" alt="The connections: four devices reach the bridge directly, and the garden sensor reaches it through the desk panel.">
</picture>

</div>

<div class="beside">

[Find a good place](range.md#place) shows the signal while you carry a device around.

You see how it changes from place to place, and can compare a relay with the straight way to the bridge.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-place-dark.webp">
  <img width="560" src="./images/page-place-light.webp" alt="Find a good place: the signal of the garden sensor gets better from bar to bar and is excellent now, through the desk panel. Below, you can try another connection and turn on a sound.">
</picture>

</div>

## The story behind it

Why build another bridge? [Connecting ESP32 Devices to Home Assistant with ESP-NOW](https://gegia.dev/espnow2mqtt) is an article by the author about how the project came together.

## License and warranty

espnow2mqtt is free and comes as it is, without any warranty, so you use it at your own risk. The [license](../LICENSE) has the exact terms. Don't rely on it alone where a failure could hurt someone or cause damage, such as with locks, heating or relays that switch mains power.

[Apache License 2.0](../LICENSE). Firmware built with ESPHome falls under the GPL-3.0 as a whole. Not affiliated with Home Assistant, ESPHome or Espressif.
