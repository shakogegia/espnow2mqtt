<p align="center">
  <img src="docs/public/icon.svg" width="88" height="88" alt="">
</p>

<h1 align="center">espnow2mqtt</h1>

<p align="center">
  A bridge that connects your ESP32 devices to Home Assistant, over ESP-NOW and MQTT
</p>

<p align="center">
  <a href="https://shakogegia.github.io/espnow2mqtt/">Website</a> ·
  <a href="https://shakogegia.github.io/espnow2mqtt/flash">Install</a> ·
  <a href="https://shakogegia.github.io/espnow2mqtt/esphome">Connect your devices</a> ·
  <a href="https://shakogegia.github.io/espnow2mqtt/troubleshooting">Troubleshooting</a> ·
  <a href="CHANGELOG.md">Changelog</a>
</p>

A bridge, also called a gateway, that connects your own ESP32 and ESP8266 devices to Home Assistant, the way Zigbee2MQTT connects Zigbee devices. You write the devices with ESPHome or Arduino, as you do now.

These devices never join Wi-Fi. They wake, send a short packet and sleep again, so they can run on a small battery. An ESP32 bridge receives those packets and talks MQTT to Mosquitto, and Home Assistant does the rest.

[Connecting ESP32 Devices to Home Assistant with ESP-NOW](https://gegia.dev/espnow2mqtt) tells why the project exists and how it came together.

<picture>
  <source media="(max-width: 600px) and (prefers-color-scheme: dark)" srcset="docs/images/overview-narrow-dark.svg">
  <source media="(max-width: 600px)" srcset="docs/images/overview-narrow-light.svg">
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/overview-dark.svg">
  <img src="docs/images/overview-light.svg" alt="Sensors send readings to the bridge over ESP-NOW, and the bridge passes them on to Home Assistant over MQTT. A lamp that you switch in Home Assistant gets its command the other way.">
</picture>

## Install

You need an ESP32 with Wi-Fi for the bridge, a second ESP32 or an ESP8266 to connect to it, a computer with Chrome, Edge or Firefox, and Home Assistant with MQTT. [Getting started](https://shakogegia.github.io/espnow2mqtt/start) goes through it in order:

1. [Install the bridge from your browser](https://shakogegia.github.io/espnow2mqtt/flash). It asks for your Wi-Fi. If the Wi-Fi changes later, use [Connect to Wi-Fi](https://shakogegia.github.io/espnow2mqtt/flash#_2-connect-it-to-wi-fi) on the same page.
2. [Add it to Home Assistant](docs/integration.md) with the ESP-NOW integration.
3. Connect your devices [with ESPHome](docs/esphome.md) or [with Arduino](docs/arduino.md), and [pair](docs/pairing.md) them. To try the bridge first, [install the test device](https://shakogegia.github.io/espnow2mqtt/test-device) on a second board.

Instead of Wi-Fi, the bridge can use [a USB cable](https://shakogegia.github.io/espnow2mqtt/usb) to the computer that runs Home Assistant. You can install either one from the browser or with ESPHome. [Set up a bridge](docs/bridges.md) helps you choose.

## What it does

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/page-dark.webp">
  <img width="480" src="docs/images/page-light.webp" alt="The ESP-NOW page in Home Assistant. It shows a device with a low battery, the bridge, and five devices with their signal, packet loss and battery.">
</picture>

_The page in Home Assistant, with a simulated bridge and made-up devices._

- **New devices appear in Home Assistant by themselves.** A device describes its own entities once, when it pairs. The bridge turns that description into MQTT discovery messages. You never reflash the bridge to add a device.
- **Many kinds of devices work.** Sensors, motion and door contacts, remotes, relays, lights, blinds, valves, locks, fans and thermostats, each as what it is in Home Assistant. There is [an example for most of them](docs/examples.md).
- **Devices report values and events.** Values are readings such as temperature, a counter, or battery level. Events are button presses. Both work with devices that deep-sleep between sends.
- **Devices can run any Home Assistant action by name**, such as `light.turn_on` on `light.living_room`. Home Assistant asks you first, and runs it only if you allowed it for that device.
- **Devices can read Home Assistant states.** The bridge caches the entity states that devices ask for, and answers from the cache when a device wakes.
- **Home Assistant can send commands to a sleeping device.** The bridge holds each command and delivers it in its reply to the device's next packet.
- **Relays extend the range**, a bit like a mesh. Any device on mains power can [be a relay](docs/relay.md) for devices that are too far from the bridge, and they find it by themselves. It works with up to two relays in a row.
- **ESP32 devices get new firmware over ESP-NOW**, through the bridge, without a cable or Wi-Fi. [Updates (OTA)](docs/updates.md) are signed with your key. ESP8266 devices can do this too, but [with a risk](docs/updates.md#esp8266).
- **Every packet is encrypted and signed, and replays are refused.** A device pairs only while you allow pairing from Home Assistant.

Devices must use this project's packet format. Other ESP-NOW products don't work unless someone writes a decoder for their format.

## Why build it

No existing project meets these requirements together. The closest, EnigmaIOT, has device-described discovery and real encryption. Its code hasn't changed since 2022, it has no state cache, and it has no way to call Home Assistant actions. ESPHome's own ESP-NOW support can carry the packets, but its shared entities are fixed when you build the firmware. Read the comparison and its sources in [Alternatives considered](docs/alternatives.md).

The bridge firmware uses ESPHome for Wi-Fi, over-the-air updates, logging, and the MQTT client. This project adds the packet format, the encryption, pairing, and the discovery publishing as an ESPHome external component.

## Documents

Read them as a website at [shakogegia.github.io/espnow2mqtt](https://shakogegia.github.io/espnow2mqtt/), or here:

**Get started**

- [Getting started](docs/start.md) goes from nothing to a first device that works.
- [Supported boards](docs/boards.md) says which chips work, and how to try a board that isn't listed.

**Bridge**

- [Set up a bridge](docs/bridges.md) helps you choose how it connects, [over Wi-Fi](https://shakogegia.github.io/espnow2mqtt/flash) or [over USB](https://shakogegia.github.io/espnow2mqtt/usb), and how you install it, from the browser or with ESPHome ([Wi-Fi](docs/install.md), [USB](docs/usb-esphome.md)).
- [Look after the bridge](docs/bridge.md) covers updates and the Wi-Fi. [Back up and replace it](docs/backup.md) is about a new board, and there is a page about [its LED](docs/led.md).
- [Print a case](docs/enclosure.md) for it.

**Home Assistant**

- [Add the bridge](docs/integration.md) installs the integration.
- [The ESP-NOW page](docs/home-assistant.md) shows and pairs your devices.

**Connect your devices**

- [With ESPHome](docs/esphome.md) shows how a normal ESPHome config becomes one for the bridge.
- [With Arduino](docs/arduino.md) is for your own sketches.
- [Pair a device](docs/pairing.md) also says what to do if it doesn't work.
- [Run on a battery](docs/battery.md) says how to make it last.
- [Update over ESP-NOW (OTA)](docs/updates.md) installs new firmware without a cable or Wi-Fi.
- [Device types](docs/types.md) lists everything that a device can be, and [How devices behave](docs/devices.md) says what to expect from them.
- [Examples](docs/examples.md) shows how to connect different things. Two of them install from the browser: the [test device](https://shakogegia.github.io/espnow2mqtt/test-device) and the [ready-made sensor](https://shakogegia.github.io/espnow2mqtt/sensor).
- [Extend the range](docs/range.md) helps you choose between a [relay](docs/relay.md) and [another bridge](docs/another-bridge.md).

**Control and help**

- [Control things with a device](docs/actions.md) compares [an automation](docs/button-automation.md), [direct control](docs/direct-control.md) without Home Assistant, and [a device that decides itself](docs/device-actions.md).
- [Troubleshooting](docs/troubleshooting.md) explains the messages and what to try.

**Advanced**

- [How it works](docs/design.md) explains the packet format, security, pairing, MQTT topics, and the two ways to build the bridge.
- [Protocol reference](docs/protocol.md) defines the byte layouts, the validation rules, and the Home Assistant discovery mapping.
- [Alternatives considered](docs/alternatives.md) compares existing ESP-NOW gateways and ESPHome's own components with this project's requirements.
- [Hardware test](docs/hardware-test.md) is a checklist that tries everything once.

## Build and test

The bridge's ESPHome component is in `components/espnow2mqtt` and the one for devices in `components/espnow2mqtt_device`. Both use the library in `lib/espnow2mqtt`, which is also [in the PlatformIO registry](https://registry.platformio.org/libraries/shakogegia/espnow2mqtt).

| Command | What it does |
|---|---|
| `make -j3 test` | Runs the library's tests and a simulation of the bridge with several devices over a bad radio and an attacker who replays packets |
| `make bridge-sim` | Runs the bridge's ESPHome component on this computer |
| `make test-versions` | Runs older versions of the library with this one: old bridges with new devices, and the other way around |
| `make test-ha` | Gives the bridge's messages and the blueprint to Home Assistant's own code. Needs Python 3.14 or later |
| `make test-yaml` | Checks what the ESPHome device component accepts and refuses |
| `make bridge` | Builds the bridge firmware. It is for the ESP32, and `CHIP=esp32s3` picks another chip |
| `make examples`, `make esphome-examples` | Builds the example devices |
| `make test-enclosure` | Checks that the printable case fits the boards. Needs OpenSCAD |
| `make target` | Builds the library on its own for a chip |
| `npm ci && npm run dev` in `docs` | Shows the website on this computer. Needs Node.js 22 |

The tests need `g++`, `make`, `curl` and Python 3. `make test-ha` needs Python 3.14 or later: it uses `python3.14` if that is on the `PATH`, and otherwise `python3`. To use another interpreter, run `make test-ha HA_PYTHON=/path/to/python3.14`. The firmware builds need PlatformIO, and the first ESPHome build downloads several GB of tools. `E2M_SIM_SEEDS=5000 make -j3 sim` runs the simulation for longer.

GitHub Actions runs all of these on every push.

## Requirements

| Id | Requirement |
|---|---|
| R1 | Any number of devices appear in Home Assistant through MQTT discovery, with no bridge reflash per device. |
| R2 | Values and events arrive from devices that deep-sleep between sends. |
| R3 | A device can run any Home Assistant action by name, within an allowlist. |
| R4 | A device gets Home Assistant state within 100 ms of its wake packet, from a cache on the bridge. |
| R5 | Packets are authenticated and replay-protected, including broadcasts. A new device pairs only while pairing is allowed. |
| R6 | Relays can extend the range without changes to existing devices. |
| R7 | The bridge runs on an ESP32 with Wi-Fi. It connects to Home Assistant over Wi-Fi, or over USB to the computer that runs Home Assistant. |

## Roadmap

Everything above is built. **ESP-NOW Long Range mode**, for devices that are far away, isn't yet.

[Open an issue](https://github.com/shakogegia/espnow2mqtt/issues) if you miss something else.

## Contributing

[Contributing](CONTRIBUTING.md) explains how to build, test and send a change. Report a security problem in private, as [Security](SECURITY.md) describes. [Changelog](CHANGELOG.md) lists what changed in each version.

## License

Copyright 2026 Shalva Gegia. Licensed under the [Apache License 2.0](LICENSE).

espnow2mqtt is free and comes as it is, without any warranty, so you use it at your own risk. The [license](LICENSE) has the exact terms. Don't rely on it alone where a failure could hurt someone or cause damage, such as with locks, heating or relays that switch mains power.

The ESPHome components in `components/` compile against ESPHome's C++ code, which is [GPL-3.0](https://github.com/esphome/esphome/blob/dev/LICENSE). If you distribute firmware built with ESPHome, such as the bridge, the GPL-3.0 applies to that firmware as a whole. The library in `lib/espnow2mqtt` doesn't use ESPHome.
