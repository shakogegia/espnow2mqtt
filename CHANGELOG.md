# Changelog

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the versions follow [Semantic Versioning](https://semver.org/). Before 1.0.0, any version can change the packet format, and then the bridge and all devices need the new version.

One version number covers everything in the repo: the bridge, the ESPHome components and the device library.

## [Unreleased]

### Added

- ESP8266 boards, such as the NodeMCU and the D1 mini, can be devices, in ESPHome and in Arduino. The bridge still needs an ESP32. An ESP8266 has not run on real hardware either ([#17](https://github.com/shakogegia/espnow2mqtt/issues/17)).

## [0.1.0] - 2026-12-23

The first version. It passes its tests and simulations, but **nothing has run on real hardware yet**, and nobody else has reviewed the security design.

### Added

- The bridge, as an ESPHome external component for any ESP32 with Wi-Fi. It connects ESP-NOW devices to an MQTT broker, and Home Assistant finds them by itself.
- A device component for ESPHome, and a device library for Arduino and ESP-IDF.
- Pairing with **Pair new devices** and an optional pairing code, and a **Forget device** button for each device.
- Encrypted and signed packets, with replays refused.
- Commands to sleeping devices. Old commands expire.
- Home Assistant states for devices, from a cache on the bridge.
- Home Assistant actions from devices, with a blueprint that lists what each device may do.
- Signal strength, packet loss and last seen for each device.

### Known problems

- A broker can have only one bridge ([#10](https://github.com/shakogegia/espnow2mqtt/issues/10)).
- If the bridge breaks, every device has to be paired again ([#6](https://github.com/shakogegia/espnow2mqtt/issues/6)).

[Unreleased]: https://github.com/shakogegia/espnow2mqtt/compare/v0.1.0...HEAD
[0.1.0]: https://github.com/shakogegia/espnow2mqtt/releases/tag/v0.1.0
