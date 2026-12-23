# Changelog

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the versions follow [Semantic Versioning](https://semver.org/). Before 1.0.0, any version can change the packet format, and then the bridge and all devices need the new version.

One version number covers everything in the repo: the bridge, the ESPHome components and the device library.

## [Unreleased]

## [0.1.0] - 2026-12-23

The first version. It passes its tests and simulations, but **nothing has run on real hardware yet**, and nobody else has reviewed the security design.

### Added

- The bridge, as an ESPHome external component. It connects ESP-NOW devices to an MQTT broker, and Home Assistant finds them by itself.
- A device component for ESPHome, and a device library for Arduino and ESP-IDF.
- Pairing with **Permit join** and an optional pairing code, and a **Forget** button for each device.
- Encrypted and signed packets, with replays refused.
- Commands to sleeping devices. Old commands expire.
- Home Assistant states for devices, from a cache on the bridge.
- Home Assistant actions from devices, with a blueprint that lists what each device may do.
- Signal strength, packet loss and last seen for each device.

### Known problems

- **Packet loss** ignores retries, so it reads too low. Don't use it to judge the range ([#5](https://github.com/shakogegia/espnow2mqtt/issues/5)).
- A broker can have only one bridge ([#10](https://github.com/shakogegia/espnow2mqtt/issues/10)).
- If the bridge breaks, every device has to be paired again ([#6](https://github.com/shakogegia/espnow2mqtt/issues/6)).

[Unreleased]: https://github.com/shakogegia/espnow2mqtt/compare/v0.1.0...HEAD
[0.1.0]: https://github.com/shakogegia/espnow2mqtt/releases/tag/v0.1.0
