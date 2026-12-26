# Getting started

Your sensors, buttons and lamps talk to a small board, the **bridge**, which passes everything on to Home Assistant. They use **ESP-NOW** for that, a radio link that these boards have built in and that needs no Wi-Fi. This page goes from nothing to a first device that works.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/sketches/overview-dark.svg">
  <img width="560" src="./images/sketches/overview-light.svg" alt="Sensors, buttons and lamps talk to the bridge over ESP-NOW. The bridge talks MQTT to a broker, which often runs on the same computer as Home Assistant.">
</picture>

## What you need

- **Home Assistant**, 2026.10 or later.
- **An MQTT broker**, which passes the messages between the bridge and Home Assistant. If you have none, [step 1](#mqtt) installs it.
- **A board for the bridge:** an ESP32 with Wi-Fi, such as an ESP32, S3, C3 or C6. If you can choose, take one with [a good antenna](boards.md#bridge-board), and use a very small board for the device. See also [Supported boards](boards.md).
- **A second board for a device:** another ESP32, or an ESP8266 such as a NodeMCU or a D1 mini.
- **A USB cable that carries data.** Many charging cables don't.
- **A computer with Chrome, Edge, or Firefox 151 or later**, to install the firmware from the browser.

Only if you want to build the firmware yourself, or have none of these browsers, you need **ESPHome** 2026.12 or later, for example as the Home Assistant app.

You don't need a sensor, wires or any programming to try it.

## 1. Set up MQTT {#mqtt}

MQTT is how the bridge and Home Assistant talk to each other. The messages go through a small server, the broker, which Home Assistant can install for you. If **MQTT** is already listed under **Settings > Devices & services**, go to the next step.

1. Open **Settings > Devices & services**, select **Add integration** and search for MQTT.
2. Choose **Use the official Mosquitto Mqtt Broker app**. Home Assistant installs it and makes its own login.

If Home Assistant runs in a container, it has no apps. Run a broker such as [Mosquitto](https://mosquitto.org/download/) yourself, and enter its address and login instead.

## 2. Install the bridge

For most homes, a bridge on Wi-Fi is right: **[install it from your browser](flash.md)**. You connect the board, press a button and enter your Wi-Fi.

Instead of Wi-Fi, it can use a USB cable to the computer that runs Home Assistant. And instead of the browser, you can install either one with ESPHome. [Set up a bridge](bridges.md) helps you choose.

## 3. Add it to Home Assistant

[Install the ESP-NOW integration](integration.md) from the Marketplace or with HACS. It finds the bridge and adds the **ESP-NOW** page, where you pair devices.

## 4. Install a first device

[Install the test device](test-device.md) on the second board, from your browser. There is nothing to wire. It has a measurement, a switch and a button to try. Its page goes on with pairing, which is also the next step here.

## 5. Pair it with the bridge {#pair}

Until you pair it, the device doesn't show up in Home Assistant.

1. Put the device within about a meter of the bridge, and leave it on. Any USB power will do.
2. In Home Assistant, open **ESP-NOW** in the sidebar and select **Pair new device**. A countdown of 2 minutes starts.

   <picture>
     <source media="(prefers-color-scheme: dark)" srcset="./images/page-pairing-dark.webp">
     <img width="260" src="./images/page-pairing-light.webp" alt="The page looks for a device for two minutes, and says to power the device now, close to the bridge.">
   </picture>

3. Wait a few seconds. A new device finds the bridge by itself, so you don't press anything on it.
4. If nothing happens, unplug the device and plug it in again while the countdown runs.

It worked when the page says that the device **is paired**. The device is then listed there, and also under the MQTT integration. For the test device, turn on its **LED** switch to see the board react.

A board that was paired before doesn't look for a bridge by itself. During the countdown, hold its **BOOT** button, or **FLASH** on an ESP8266, for 3 seconds and let go. For anything else, see [A device doesn't pair](pairing.md#a-device-doesn-t-pair).

## 6. Make your own

- **You have a sensor for temperature, light or a door:** the [ready sensor](sensor.md) needs no config.
- **You want something else:** look for it in the [examples](examples.md), or see [the three ways to make a device](devices.md).

If something doesn't work, [Troubleshooting](troubleshooting.md) explains the messages and what to try.
