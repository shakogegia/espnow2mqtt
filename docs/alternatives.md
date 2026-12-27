# Alternatives considered

Before writing espnow2mqtt, we looked for an existing project that meets its [requirements](#requirements). None meets R1 (discovery), R4 (cached state), and R5 (security) together. This page records what was checked on 2026-12-22, so the decision can be checked again later.

Each claim comes from the project's source, README, or docs unless it is marked "inferred".

## Requirements

These are the requirements that the project was built for.

| Id | Requirement |
|---|---|
| R1 | Any number of devices appear in Home Assistant through MQTT discovery, with no bridge reflash per device. |
| R2 | Values and events arrive from devices that deep-sleep between sends. |
| R3 | A device can run any Home Assistant action by name, within an allowlist. |
| R4 | A device gets Home Assistant state within 100 ms of its wake packet, from a cache on the bridge. |
| R5 | Packets are authenticated and replay-protected, including broadcasts. A new device pairs only while pairing is allowed. |
| R6 | Relays can extend the range without changes to existing devices. |
| R7 | The bridge runs on an ESP32 with Wi-Fi. It connects to Home Assistant over Wi-Fi, or over USB to the computer that runs Home Assistant. |

## ESPHome's own ESP-NOW components

ESPHome 2026.12.2 was the latest release when we checked.

- **`espnow:`** arrived in ESPHome 2025.8.0. It sends, receives, and broadcasts raw bytes. It has no packet format and no link encryption. With Wi-Fi connected, it follows the router's channel. ([docs](https://esphome.io/components/espnow/))
- **`packet_transport` with its `espnow` platform** arrived in 2025.11.0. It shares only sensors and binary sensors. The receiving node must declare every remote sensor in its YAML, so new devices need a reflash. Its XXTEA encryption works with broadcasts. Its rolling code writes to flash at every boot, which means every wake for a deep-sleeping ESP32. The receiver doesn't save counters, so a reboot of the receiver reopens old packets to replay (inferred). ([docs](https://esphome.io/components/packet_transport/))
- **`entity_transport` and `packet_interface`** arrived in 2026.12.0. They also share only sensors and binary sensors, also declared one by one. Their rolling code needs a session between two devices, which doesn't fit broadcasts or sleeping devices (inferred). ([docs](https://esphome.io/components/entity_transport/))
- **Sub-devices** (`esphome: devices:`) arrived in 2025.7.0. They are fixed when the firmware is built. ([release blog](https://esphome.io/blog/2025/07/16/esphome-2025-7/))

**Conclusion.** ESPHome can't create entities at runtime, so it can't meet R1 alone. It is still the best base for the bridge firmware: Wi-Fi, over-the-air updates, logs, and an MQTT client that can publish raw discovery messages and subscribe to wildcard topics from C++.

## Community projects

R1 to R7 are the [requirements](#requirements). Y means yes, P means partly, and N means no.

| Project | Stack, license | Last commit, stars | R1 | R2 | R3 | R4 | R5 | R6 | ESP32-C3 |
|---|---|---|---|---|---|---|---|---|---|
| [EnigmaIOT](https://github.com/gmag11/EnigmaIOT) | Arduino, MIT | 2022-08, 251 | Y. The node describes its entities | Y | P. Fixed topic | P. One queued downlink | Best. ECDH, ChaCha20-Poly1305, counter. A gateway reboot makes every node pair again | N | Untested (inferred) |
| [zh_gateway](https://github.com/aZholtikov/zh_gateway) and [zh_network](https://github.com/aZholtikov/zh_network) | ESP-IDF, Apache-2.0 | 2024-07 and 2026-06, 21 and 133 | P. Fixed list of device types | Y | N (inferred) | N (inferred) | N | Y. On-demand routes | Likely (inferred) |
| [espressif/esp-now](https://github.com/espressif/esp-now) | ESP-IDF, Apache-2.0 | 2026-11, 834 | N. A toolkit | Y | N | N | P. No replay protection | Y. TTL, dedupe, signal threshold | Y (inferred) |
| [ESPNow2Mqtt](https://github.com/eccnil/ESPNow2Mqtt) | Arduino, no license | 2021-12, 141 | N | Y | P | Y. Answers from the gateway's store | Broken. Fixed IV and counter, no MAC | N | Untested (inferred) |
| [EspNowFloodingMesh](https://github.com/arttupii/EspNowFloodingMesh) | Arduino and Node.js, MPL-2.0 | 2021-02, 78 | N (inferred) | P. Time sync on each wake | Y | Y. From an MQTT cache | Weak. Fixed IV, CRC16 | Y. Flooding with TTL | Untested (inferred) |
| [Tasmota TasMesh](https://github.com/arendst/Tasmota/blob/development/info/xdrv_57_tasmesh.md) | Tasmota, GPL-3.0 | 2026-12, 25k | P. Proxies the node's own MQTT (inferred) | P | Y | N | P. 4-bit counter | P | N. Nodes are ESP8266 only |
| [CapiBridge](https://github.com/PricelessToolkit/CapiBridge) | Arduino, unclear | 2026-10, 159 | P. Fixed JSON keys | Y | N | N (inferred) | N | N | Y |
| [SPSP](https://github.com/dbnk0/spsp) | ESP-IDF and Linux, Apache-2.0 | 2026-09, 1 | N | Y | Y | P | Weak. 1-byte checksum | N | P |

Also looked at and set aside: `tanishqmanuja/espnow2mqtt` (discovery for switches and binary sensors only), `SFNFIH/espnow2mqtt` (no authentication field in its frame), `avenhaus/espnow_bridge` (from 2022), `nopnop2002/esp-idf-espnow-gateway` (uplink only), ESPythoNOW (needs a Linux Wi-Fi card in monitor mode), and esp-mesh-lite (a Wi-Fi mesh, not ESP-NOW).

**Conclusion.** EnigmaIOT is the closest complete system. It has had no commits since 2022, it has no state cache or path to Home Assistant actions, and its keys are lost when the gateway reboots. No project lets a device run a Home Assistant action by name (inferred).

## Ideas taken from these projects

None of them fits as it is, but several solved a part of the problem well:

| Idea | From | Where it went in the design |
|---|---|---|
| The device describes its entities, and the bridge turns that into discovery messages | EnigmaIOT | Description and `DESCRIBE` |
| Name an entity once, then send a 1-byte id | MQTT-SN style, embedblocks `espnow-mqtt` | Entity ids in reports |
| One wake packet gets cached state back | ESPNow2Mqtt, EspNowFloodingMesh | `HELLO` and `STATE` |
| A rolling counter, with the boot count in flash and the packet count in RTC memory | ESPHome `packet_transport`, changed so a wake doesn't write flash | `epoch` and `counter` |
| Pairing only while allowed, only at close range, with key exchange | esp-now `espnow_ctrl_responder_bind`, EnigmaIOT, SFNFIH | Pairing |
| Relay header with TTL and dedupe. Battery nodes never relay | espressif/esp-now, EspNowFloodingMesh | Relays |
| Probe every channel and pick the strongest bridge | SPSP, WLED WiZmote | The channel search |
| The radio on its own chip, so it isn't tied to the router's channel | CapiBridge | The [bridge on a USB cable](usb.md) |
| Packet loss per device, from the counters | EnigmaIOT | Diagnostics topic |
