# Design

This document explains how espnow2mqtt works and why. The [protocol reference](protocol.md) has the exact byte layouts, validation rules, and discovery mapping. The open decisions are listed at the end.

## The parts

```
device ──ESP-NOW──> bridge ──MQTT──> Mosquitto ──> Home Assistant
                                          ^             │
                                          └─ mqtt_statestream (entity states)
```

- **Device.** Any ESP32 that uses the device library. It sleeps, wakes, sends, and sleeps again.
- **Bridge.** An ESP32-C3 that is always on. It runs ESPHome plus this project's external component.
- **Mosquitto.** The MQTT broker that Home Assistant already uses.
- **Home Assistant package.** A YAML package from this repo with the automation that runs actions for devices and the allowlist for those actions.
- **`mqtt_statestream`.** A built-in Home Assistant integration that publishes entity states to MQTT, retained. The bridge reads entity states from it.

## Data shapes

Five shapes carry everything. The rest of the design follows from them.

| Shape | Lives in | What it holds |
|---|---|---|
| **Device record** | Bridge flash, one per paired device | MAC address, device key, last accepted (`epoch`, `counter`) pair, description, allowed actions |
| **Description** | Sent once by the device, stored in its device record | Device name, model, firmware version, expiry time, and a list of entities. Each entity has a 1-byte id, a kind, a key, a name, and optional fields such as unit and device class |
| **Report** | Packet, device to bridge | Pairs of entity id and value, and events |
| **State cache** | Bridge RAM | The latest state and attributes of the Home Assistant entities that devices watch |
| **Downlink queue** | Bridge RAM, one per device | Commands from Home Assistant that wait for the device's next packet |

Entity kinds in the first version: `Sensor`, `BinarySensor`, `Event`, `TextSensor`, and the controls `Number`, `Switch`, `Select`, and `Button`. A control is an entity that Home Assistant can set. The bridge queues each change for the device.

Each entity also has a key, such as `temperature`. The key names the entity in MQTT topics and in the state JSON, so it is limited to lowercase letters, digits, and underscores. The id is for packets and the key is for Home Assistant.

The 1-byte entity id keeps reports small. A device sends its full description only once. After that, it sends `id: value` pairs, so a report with ten values still fits in one 250-byte packet.

A CRC-16 of the encoded description goes in every packet header. If the bridge lost the description, or the device firmware changed it, the hashes differ. The bridge then doesn't use the report and asks the device to describe itself again. The device sends its description and then the report. A CRC-16 is enough here because the hash only detects change. The tag already stops forgery.

The bridge decodes each description as untrusted input. It rejects bad keys, duplicate ids or keys, a `Select` or `Event` with no options, a `Number` with no range, and unknown kinds. Code after the decoder can then trust the description. The packet format allows a description of about 55 KB. The bridge refuses one over 2048 bytes, so that one device can't fill its memory.

## Packets

ESP-NOW v1 carries at most 250 bytes. Every device and the bridge use v1 frames, so ESP32 and ESP8266 devices can share one bridge.

| Field | Bytes | Encrypted | Signed | Notes |
|---|---|---|---|---|
| `magic` | 2 | no | yes | `E2`. Lets a receiver drop foreign ESP-NOW traffic fast |
| `version` | 1 | no | yes | Protocol version |
| `type` | 1 | no | yes | See the packet types below |
| `origin` | 6 | no | yes | MAC address of the node that created the packet. A relay doesn't change it |
| `epoch` | 4 | no | yes | Counts the device's cold boots. Saved to flash, so it changes rarely |
| `counter` | 4 | no | yes | Counts packets within one epoch. Kept in RTC memory, so it survives deep sleep |
| `desc_hash` | 2 | no | yes | CRC-16 of the device's encoded description |
| `ttl` | 1 | no | no | Hops left. Relays lower it, so it can't be signed |
| payload | up to 221 | yes | yes | Depends on `type` |
| `tag` | 8 | no | n/a | The authentication tag |

That is 29 bytes of overhead, which leaves 221 bytes of payload. `ttl` is the last header byte, so the signed part of the header is one block, bytes 0 to 19. `PairReq` and `PairResp` travel unencrypted and without a tag, so they can carry 229 bytes. The [protocol reference](protocol.md#frames) has the offsets and the payload layouts.

### Packet types

| Type | Direction | Payload |
|---|---|---|
| `PairReq` | device to bridge | Device public key. Sent unencrypted while pairing is allowed |
| `PairResp` | bridge to device | Bridge public key and the result |
| `Describe` | device to bridge | The description, split across several packets if it is too long for one |
| `Report` | device to bridge | Entity values and events |
| `Hello` | device to bridge | "I am awake." Can list the Home Assistant entities whose state the device wants |
| `Call` | device to bridge | A Home Assistant action, its target entities, and its data |
| `State` | bridge to device | Cached Home Assistant states |
| `Set` | bridge to device | Queued commands for the device's controls |
| `Ack` | bridge to device | The counter it confirms, a flag for "commands waiting", and a flag for "describe again" |

The bridge answers every packet that it accepts with `Ack`, `State`, or `Set`. A device that has nothing more to say goes back to sleep after the answer. A device that gets no answer resends the same bytes. The bridge recognizes the resent packet by its sequence number and answers it again, but doesn't publish it twice. A device that sees "commands waiting" sends a `Hello` and gets the `Set`.

## Security

ESP-NOW's own encryption can't be used. It doesn't work for broadcasts, it allows at most 17 encrypted peers, and ESPHome doesn't support it. espnow2mqtt encrypts at the packet level instead.

- **Cipher.** AES-CCM with an 8-byte tag and a 128-bit key. Each device has its own key. ESP32 chips have AES hardware, and mbedTLS provides AES-CCM on both ESP-IDF and Arduino. The library calls it through the PSA Crypto API. ESP-IDF 6 comes with mbedTLS 4, which no longer makes the older `mbedtls_ccm` functions public. mbedTLS 3.6, which Arduino uses, has the PSA API too. ChaCha20-Poly1305, which EnigmaIOT and Tasmota use, was the alternative. It has no hardware support on the ESP32-C3.
- **What gets signed.** The header fields marked "signed" are authenticated but not encrypted, so the bridge can read `origin` and the counters before it decrypts. `ttl` stays outside the signature so that relays can lower it.
- **Nonce.** A direction byte, `epoch`, `counter`, and four zero bytes. The key belongs to one device, so `origin` would add nothing. The device and the bridge share that key, and the direction byte keeps their nonces apart. A nonce never repeats for one key while each side raises its `epoch` at each cold boot. The bridge keeps its counter only in RAM, so it raises its `epoch` at every boot and saves it to flash before it sends anything. It uses one counter for all devices.
- **Replay protection.** The bridge processes a packet only if its (`epoch`, `counter`) pair is higher than the last pair it accepted from that device. An equal pair means that the device resent its last packet, so the bridge only answers it again. The bridge refuses a lower pair. It records the pair only after the tag verifies, so a forged packet can't move it. The bridge saves the last pair to flash every few minutes and at a clean shutdown. After a crash, an attacker could replay only packets sent since the last save.
- **Device keys.** Pairing creates them. Nothing is typed into a config file.

### Pairing

1. In Home Assistant, you press the bridge's **Permit join** button. Pairing stays allowed for 2 minutes.
2. You hold the new device near the bridge and start its pairing mode.
3. The device broadcasts `PairReq` with an X25519 public key.
4. The bridge accepts the request only while pairing is allowed and only if the signal is strong. That means the device has to be close.
5. The bridge answers with its own public key. Both sides derive the device key from the shared secret.
6. The device sends `Describe`, encrypted with the new key. Its entities appear in Home Assistant.

A device is removed from Home Assistant's device page, or with a **Forget** button on the device. The bridge then deletes the device record.

## MQTT topics

| Topic | Direction | Retained | Payload |
|---|---|---|---|
| `espnow2mqtt/bridge/availability` | bridge to HA | yes | `online` or `offline`. The broker publishes `offline` as the bridge's last will |
| `homeassistant/device/espnow2mqtt_<mac>/config` | bridge to HA | yes | Device-based discovery. One message holds the device and all its entities, with `via_device` set to the bridge |
| `homeassistant/device/espnow2mqtt_bridge_<mac>/config` | bridge to HA | yes | Discovery of the bridge itself, with one connectivity sensor |
| `espnow2mqtt/<mac>/state` | bridge to HA | no | JSON object of entity values |
| `espnow2mqtt/<mac>/event/<key>` | bridge to HA | no | `{"event_type": …}` |
| `espnow2mqtt/<mac>/set/<key>` | HA to bridge | no | New value for a control. Queued for the device |
| `espnow2mqtt/<mac>/call` | bridge to HA | no | `{"action": …, "target": …, "data": …}`. The Home Assistant package runs it |
| `espnow2mqtt/<mac>/diagnostics` | bridge to HA | no | Signal strength, last seen, packet loss |
| `statestream/<domain>/<object_id>/…` | HA to bridge | yes | Entity states from `mqtt_statestream` |

Each `Event` entity gets its own event topic, because Home Assistant's MQTT `event` platform reads one topic per entity.

Home Assistant doesn't drop an entity when a new discovery message leaves it out. When a device's new description lacks an entity, or moves it to another platform, the bridge first publishes a message that [removes the old entity](protocol.md#entity-removal).

Values from sleeping devices are not retained. The description carries an expiry time in seconds, and the discovery config of each sensor and binary sensor sets `expire_after` from it. Those are the only MQTT platforms that accept `expire_after`. The entity becomes unavailable when reports stop, and Home Assistant restores the last state after it restarts.

## Actions by name

The bridge doesn't know Home Assistant actions. It publishes each `Call` to `espnow2mqtt/<mac>/call`, and the Home Assistant package runs it. The package checks the action against that device's allowlist first.

The allowlist lives in Home Assistant, not on the bridge. Anyone who forges a packet would still need the device key. The allowlist limits the damage from a stolen or broken device.

## The two builds

**Build A, a Wi-Fi bridge (first).** The ESP32-C3 joins Wi-Fi and runs ESPHome. It talks to Mosquitto through ESPHome's `mqtt:` component and to devices through ESPHome's `espnow:` component.

- ESP-NOW must use the router's Wi-Fi channel. Devices find the bridge by probing each channel and remember the channel in RTC memory. Fix the router's 2.4 GHz channel so that devices rarely search.
- The bridge needs `power_save_mode: NONE`. Wi-Fi modem sleep drops ESP-NOW packets.

**Build B, a USB dongle (later).** The ESP32-C3 plugs into the computer that runs Home Assistant and never joins Wi-Fi, so its ESP-NOW channel stays fixed. The same bridge logic runs on the dongle. It sends MQTT publish and subscribe requests over USB serial to a small host program, and that program talks to Mosquitto. The host program holds no protocol logic, so both builds share one implementation.

## Relays

A relay is an ESP32 on mains power. It forwards packets that it can't decrypt. It needs no keys.

- A relay forwards a packet only if `ttl` is above zero, and it lowers `ttl` by one.
- A relay forwards each (`origin`, `epoch`, `counter`) only once.
- A relay forwards only packets with a signal above a threshold, so it doesn't repeat what it barely heard.
- A battery device never relays.
- The bridge remembers which relay it last heard each device through, and sends replies the same way.

Devices set `ttl` to 2 from the first version, so adding a relay later needs no device changes.

## ESP-NOW Long Range mode

The ESP32-C3 and ESP32-S3 support Espressif's Long Range mode, at about 2 to 2.5 times the range of 802.11b. Both ends must enable it. ESPHome's `long_range` option is not in a release yet (it is on the development branch as of 2026-12-22). The protocol doesn't depend on it.

## Open decisions

1. **How the bridge saves replay counters.** The design saves the pair every few minutes. A ping-pong nonce in each reply would close the gap after a crash, but it costs one extra exchange for a device that sends and sleeps.
2. **The statestream filter.** The bridge can subscribe to every entity, or only to the entities that devices watch. The first is simpler. The second keeps the cache small.
3. **The license** before the repo goes public. The bridge component links against ESPHome, which is GPL-3.0 for its C++ core.
4. **ESP8266 devices.** They work with ESP-NOW v1, but the device library would need a second code path for its older ESP-NOW API and crypto.
