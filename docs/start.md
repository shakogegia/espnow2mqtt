# Getting started

Your sensors, buttons and lamps talk to a small board, the **bridge**, by radio. The bridge passes everything on to Home Assistant. This page goes from nothing to a first device that works.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/sketches/overview-dark.svg">
  <img width="560" src="./images/sketches/overview-light.svg" alt="Sensors, buttons and lamps talk to the bridge over ESP-NOW. The bridge talks MQTT to a broker, which often runs on the same computer as Home Assistant.">
</picture>

## What you need

- **Home Assistant**, 2026.10 or later.
- **A board for the bridge:** an ESP32 with Wi-Fi, such as an ESP32, S3, C3 or C6. See [Supported boards](boards.md).
- **A second board for a device:** another ESP32, or an ESP8266 such as a NodeMCU or a D1 mini.
- **A USB cable that carries data.** Many charging cables don't.
- **A computer with Chrome, Edge, or Firefox 151 or later.** Without one, [install with ESPHome](install.md).

You don't need a sensor, wires or any programming to try it.

## 1. Set up MQTT {#mqtt}

MQTT is how the bridge and Home Assistant talk to each other. The messages go through a small server, the broker, which Home Assistant can install for you. If **MQTT** is already listed under **Settings > Devices & services**, go to the next step.

1. Open **Settings > Devices & services**, select **Add integration** and search for MQTT.
2. Choose **Use the official Mosquitto Mqtt Broker app**. Home Assistant installs it and makes its own login.

If Home Assistant runs in a container, it has no apps. Run a broker such as [Mosquitto](https://mosquitto.org/download/) yourself, and enter its address and login instead.

## 2. Install the ESP-NOW integration

It finds the bridge for you and adds the **ESP-NOW** page, where you pair devices. [Install it](home-assistant.md#install-the-integration) from the Marketplace or with HACS, and restart Home Assistant if it asks.

## 3. Install the bridge

For most homes, a bridge on Wi-Fi is right: **[install it from your browser](flash.md)**. You connect the board, press a button and enter your Wi-Fi. Home Assistant then finds it by itself.

Instead of Wi-Fi, it can use a USB cable to the computer that runs Home Assistant. And instead of the browser, you can install either one with ESPHome. [Set up a bridge](bridges.md) helps you choose.

## 4. Try a first device

[Install the test device](test-device.md) on the second board. There is nothing to wire. You pair it, and it shows up in Home Assistant with a measurement, a switch and a button.

## 5. Make your own

- **You have a sensor for temperature, light or a door:** the [ready sensor](sensor.md) needs no config.
- **You want something else:** look for it in the [examples](examples.md), or see [the three ways to make a device](devices.md).

If something doesn't work, [Troubleshooting](troubleshooting.md) explains the messages and what to try.
