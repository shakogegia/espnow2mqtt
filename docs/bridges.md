# Set up a bridge

The bridge, or gateway, is an ESP32 that connects your devices to Home Assistant. You need one. There are two things to choose, and each connection works with each way to install it.

**Not sure? Take [Wi-Fi, installed from the browser](flash.md).** That fits most homes.

Any ESP32 with Wi-Fi can be the bridge. If you buy one, [take an ESP32-S3-DevKitC-1](boards.md#bridge-board), because its antenna reaches farther than that of a very small board.

## 1. How it connects to Home Assistant {#connection}

The bridge passes everything that your devices send on to Home Assistant, over your Wi-Fi or over a USB cable. Wi-Fi is right for most homes, because the bridge can then be close to your devices. You can [change it later](bridge.md#change-the-connection) without pairing your devices again.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/sketches/connection-dark.svg">
  <img width="560" src="./images/sketches/connection-light.svg" alt="Over Wi-Fi, the bridge reaches Home Assistant through the router. Over USB, a cable goes from the bridge to the Home Assistant computer. In both cases, the devices talk to the bridge over ESP-NOW.">
</picture>

| | Over Wi-Fi | Over USB |
|---|---|---|
| Where it can be | Anywhere with Wi-Fi and power, such as in the middle of your devices | At the computer that runs Home Assistant |
| It needs | Your 2.4 GHz network | A free USB port on that computer |
| If the router is off | Devices can't reach Home Assistant | Nothing changes, if your MQTT broker runs on the same computer |
| If the router changes its channel | Devices have to search for the bridge | Nothing changes, the bridge has a channel of its own |

In both cases, your devices never join your Wi-Fi. They talk to the bridge over ESP-NOW.

## 2. How you install it {#install}

The board needs the bridge's firmware, which is the program that runs on it. This site can install a ready one from your browser. Or you build it in ESPHome, if you want to change something in it. The bridge does the same job either way.

| | From the browser | With ESPHome |
|---|---|---|
| Good for | Almost everybody | Your own config, or a computer without Chrome, Edge or Firefox |
| You need | A press on a button | ESPHome, and some YAML |
| Updates | From Home Assistant, on the ESP-NOW page | You install it again in ESPHome |

## Start here {#start}

Each page has all the steps for that combination.

| | From the browser | With ESPHome |
|---|---|---|
| **Over Wi-Fi** | [Wi-Fi from the browser](flash.md) | [Wi-Fi with ESPHome](install.md) |
| **Over USB** | [USB from the browser](usb.md) | [USB with ESPHome](usb-esphome.md) |

You can also have [more than one bridge](another-bridge.md), such as one on Wi-Fi and one on a cable.

## When it runs

- [Add it to Home Assistant](integration.md), if you haven't done that yet.
- [Try the test device](test-device.md), or [make your own](devices.md).
- [Look after the bridge](bridge.md): updates, its [backup](backup.md) and its [LED](led.md).
- [Print a case](enclosure.md) for it.
