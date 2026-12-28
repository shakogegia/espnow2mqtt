# Getting started

Your sensors, buttons and lamps talk to a small board, the **bridge**, which passes everything on to Home Assistant. They use **ESP-NOW** for that, a radio link that these boards have built in and that needs no Wi-Fi. This page goes from nothing to a first device that works.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/sketches/overview-dark.svg">
  <img width="560" src="./images/sketches/overview-light.svg" alt="Sensors, buttons and lamps talk to the bridge over ESP-NOW. The bridge talks MQTT to a broker, which often runs on the same computer as Home Assistant.">
</picture>

## What you need

- **Home Assistant**, 2026.10 or later.
- **An MQTT broker**, which passes the messages between the bridge and Home Assistant. If you have none, [step 1](#mqtt) installs it.
- **A board for the bridge:** an ESP32 with Wi-Fi, such as an ESP32, S3, C3 or C6. How far it reaches depends on [its antenna](boards.md#bridge-board). See also [Supported boards](boards.md).
- **A board to connect to it:** another ESP32, or an ESP8266 such as a NodeMCU or a D1 mini. It can be a device that you already have.
- **A USB cable that carries data.** Many charging cables don't.
- **A computer with Chrome, Edge, or Firefox 151 or later**, to install the firmware from the browser.

For your own devices, you also need **ESPHome** 2026.12 or later, for example as the Home Assistant app, or Arduino. You don't need either to try the bridge.

## 1. Set up MQTT {#mqtt}

MQTT is how the bridge and Home Assistant talk to each other. The messages go through a small server, the broker, which Home Assistant can install for you. If **MQTT** is already listed under **Settings > Devices & services**, go to the next step.

1. Open **Settings > Devices & services**, select **Add integration** and search for MQTT.
2. Choose **Use the official Mosquitto Mqtt Broker app**. Home Assistant installs it and makes its own login.

If Home Assistant runs in a container, it has no apps. Run a broker such as [Mosquitto](https://mosquitto.org/download/) yourself, and enter its address and login instead. Set `persistence true` in its `mosquitto.conf`, and keep its data folder outside the container. Otherwise it forgets the last value of every device when it restarts.

## 2. Install the bridge

For most homes, a bridge on Wi-Fi is right: **[install it from your browser](flash.md)**. You connect the board, press a button and enter your Wi-Fi. After that it needs only power, so it can go on any USB charger.

Instead of Wi-Fi, it can use a USB cable to the computer that runs Home Assistant, or [a network cable](ethernet-browser.md). And instead of the browser, you can install either one with ESPHome. [Set up a bridge](bridges.md) helps you choose.

## 3. Add it to Home Assistant

[Install the ESP-NOW integration](integration.md) from the Marketplace or with HACS. It finds the bridge and adds the **ESP-NOW** page, where you pair devices.

## 4. Try it with a test device

This shows that the bridge works before you change your own devices. [Install the test device](test-device.md) on the second board, from your browser. There is nothing to wire. If you'd rather start with your own device, go to [step 6](#connect) and then pair it as in step 5.

## 5. Pair it with the bridge {#pair}

Until you pair it, the device doesn't show up in Home Assistant.

1. Put the device within about a meter of the bridge, and leave it on. Any USB power will do.
2. In Home Assistant, open **ESP-NOW** in the sidebar, and select **Pair new device** and then **Start pairing**. A countdown of 2 minutes starts.

   <picture>
     <source media="(prefers-color-scheme: dark)" srcset="./images/page-pairing-dark.webp">
     <img width="260" src="./images/page-pairing-light.webp" alt="The page looks for a device for two minutes, and says to power the device now, close to the bridge, or to press its reset button.">
   </picture>

3. Wait a few seconds. A new device finds the bridge by itself, so you don't press anything on it.
4. If nothing happens, press the reset button of the board (**RST** or **EN**) while the countdown runs, or unplug it and plug it in again.

It worked when the page says that the device **is paired**. The device is then listed there, and also under the MQTT integration. For the test device, turn on its **LED** switch to see the board react.

A board that was paired before doesn't look for a bridge by itself. During the countdown, hold its **BOOT** button, or **FLASH** on an ESP8266, for 3 seconds and let go. For anything else, see [A device doesn't pair](pairing.md#a-device-doesn-t-pair).

## 6. Connect your own devices {#connect}

- **[With ESPHome](esphome.md):** take a config that you have, replace its Wi-Fi part with a few lines, and install it. [Convert an existing config](https://shakogegia.github.io/espnow2mqtt/convert) does that for you. This is the easiest way for most devices. For a new device, the **ESP-NOW** page [makes the config](esphome.md#first-device).
- **[With Arduino](arduino.md):** add the library to your own sketch.

Then [pair each device](pairing.md) once, as in step 5. When you bring it to its place, [Find a good place](range.md#place) shows how well the bridge hears it there. The [examples](examples.md) show how to connect different things. For a simple sensor, there is also a [ready-made one](sensor.md) that needs no config.

If something doesn't work, [Troubleshooting](troubleshooting.md) explains the messages and what to try. [Common questions](faq.md) has short answers, such as how far it reaches and what happens while Home Assistant is off.
