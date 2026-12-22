# espnow2mqtt

A bridge that brings battery-powered ESP-NOW devices into Home Assistant, the way Zigbee2MQTT brings in Zigbee devices.

ESP-NOW devices never join Wi-Fi. They wake, send a packet in a few milliseconds and sleep again, so they run for months on a small battery. An ESP32-C3 bridge receives those packets and talks MQTT to Mosquitto, and Home Assistant does the rest.

**Status:** in development, started 2026-12-22. The bridge firmware and a test device compile and pass host tests. Nothing has run on real hardware yet.

```
battery device ──ESP-NOW──> bridge (ESP32-C3) ──MQTT──> Mosquitto ──> Home Assistant
               <──────────                    <──────            <──
```

## What it does

- **New devices appear in Home Assistant by themselves.** A device describes its own entities once, when it pairs. The bridge turns that description into MQTT discovery messages. You never reflash the bridge to add a device.
- **Devices report values and events.** Values are readings such as temperature, a counter, or battery level. Events are button presses. Both work with devices that deep-sleep between sends.
- **Devices can run any Home Assistant action by name**, such as `light.turn_on` on `light.living_room`. A Home Assistant package in this repo runs the action, and only if the device is allowed to.
- **Devices get Home Assistant state back fast.** The bridge caches entity states from Home Assistant. A device that wakes and asks gets its answer from the cache in milliseconds.
- **Home Assistant can send commands to a sleeping device.** The bridge holds each command and delivers it in its reply to the device's next packet.
- **Every packet is encrypted and signed, and replays are refused.** A device pairs only while you allow pairing from Home Assistant.

Devices must use this project's packet format. Other ESP-NOW products don't work unless someone writes a decoder for their format.

## Why build it

No existing project meets these requirements together. The closest, EnigmaIOT, has device-described discovery and real encryption. Its code hasn't changed since 2022, it has no state cache, and it has no way to call Home Assistant actions. ESPHome's own ESP-NOW support can carry the packets, but its shared entities are fixed when you build the firmware. Read the comparison and its sources in [Alternatives considered](docs/alternatives.md).

The bridge firmware uses ESPHome for Wi-Fi, over-the-air updates, logging, and the MQTT client. This project adds the packet format, the encryption, pairing, and the discovery publishing as an ESPHome external component.

## Documents

- [Design](docs/design.md) explains the packet format, security, pairing, MQTT topics, and the two ways to build the bridge.
- [Protocol reference](docs/protocol.md) defines the byte layouts, the validation rules, and the Home Assistant discovery mapping.
- [Alternatives considered](docs/alternatives.md) compares existing ESP-NOW gateways and ESPHome's own components with this project's requirements.

## Build and test

The library is a PlatformIO library in `lib/espnow2mqtt`. Two `make` targets check it.

- `make test` downloads mbedTLS 3.6.8 into `build/`, checks its SHA-256, and runs the host tests. It needs `g++`, `make`, and `curl`. If Python has the `cryptography` package, it also rebuilds sample frames from the spec with `tools/check_vectors.py` and compares them byte for byte.
- `make target` builds `test/target` for an ESP32-C3 with the Arduino framework and the framework's own mbedTLS. It needs PlatformIO.

## Requirements

| Id | Requirement |
|---|---|
| R1 | Any number of devices appear in Home Assistant through MQTT discovery, with no bridge reflash per device. |
| R2 | Values and events arrive from devices that deep-sleep between sends. |
| R3 | A device can run any Home Assistant action by name, within an allowlist. |
| R4 | A device gets Home Assistant state within 100 ms of its wake packet, from a cache on the bridge. |
| R5 | Packets are authenticated and replay-protected, including broadcasts. A new device pairs only while pairing is allowed. |
| R6 | Relays can extend the range later without changes to existing devices. |
| R7 | The bridge runs on an ESP32-C3. Build A puts the bridge on Wi-Fi. Build B makes it a USB dongle for the computer that runs Home Assistant. |

## Roadmap

1. **Protocol and shared library (done).** The packet layout and the discovery mapping are in [the protocol reference](docs/protocol.md). The C++ library in `lib/espnow2mqtt` packs, unpacks, encrypts, and checks packets, and builds the discovery messages. Its host tests include an RFC 3610 test vector.
2. **Bridge, receive only (written, not tested on hardware).** The ESPHome external component is in `components/espnow2mqtt`, with an example in `firmware/bridge.yaml`. `examples/test-device` reports its uptime, its chip temperature, and presses of the BOOT button. `make bridge` and `make test-device` build them.
3. **Device library.** Write an Arduino and ESP-IDF library and an example device that deep-sleeps and reports. Add an ESPHome external component for devices on the same library, so a device can be plain ESPHome YAML: add the component and give each entity an `espnow2mqtt` key. ESPHome starts up more slowly than a lean Arduino sketch, so a device that wakes very often gets less battery life with it.
4. **Pairing.** Add the **Permit join** button in Home Assistant and the key exchange.
5. **Two-way traffic.** Add the state cache, action calls, the Home Assistant package, and queued commands to sleeping devices.
6. **Diagnostics.** Publish signal strength, last seen, and packet loss per device. Add channel discovery on devices.
7. **Later.** Build B (USB dongle and a host program), relays, ESP-NOW Long Range mode, and ESP8266 devices.

