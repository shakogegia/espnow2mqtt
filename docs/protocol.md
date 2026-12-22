# Protocol reference

This page defines version 1 of the espnow2mqtt packet format and the mapping from device descriptions to Home Assistant MQTT discovery. The C++ library in `lib/espnow2mqtt` implements it. [Design](design.md) explains the reasons behind it.

## Conventions

- Multi-byte integers are little-endian.
- `i32` is two's complement. `f32` is an IEEE 754 binary32 value, little-endian.
- `str` is a `u8` length followed by that many bytes. The length is 0 to 63. The bytes are UTF-8, and receivers check only the length.
- A frame is one ESP-NOW v1 frame of at most 250 bytes.

## Frames

### Header

Every frame starts with a 21-byte header.

| Offset | Size | Field | Type | Value |
|---|---|---|---|---|
| 0 | 2 | `magic` | bytes | `E2` (`0x45 0x32`) |
| 2 | 1 | `version` | `u8` | `1` |
| 3 | 1 | `type` | `u8` | [Packet type](#packet-types) |
| 4 | 6 | `origin` | bytes | MAC address of the node that created the packet. Relays don't change it |
| 10 | 4 | `epoch` | `u32` | Sender's boot count |
| 14 | 4 | `counter` | `u32` | Sender's packet count within the epoch |
| 18 | 2 | `desc_hash` | `u16` | [Description hash](#description-hash) of the device |
| 20 | 1 | `ttl` | `u8` | Hops left. Relays lower it |

Which `epoch` and `counter` the bridge uses in bridge-to-device packets is defined in a later step.

### Frame kinds

| Kind | Layout | Payload size | Used by |
|---|---|---|---|
| Sealed | header (21) \| ciphertext (n) \| tag (8) | 0 to 221 bytes | Every type except `PairReq` and `PairResp` |
| Plain | header (21) \| payload (n) | 0 to 229 bytes | `PairReq` and `PairResp` |

The ciphertext is as long as the payload.

### Encryption

Sealed frames use AES-128-CCM as defined in RFC 3610, with an 8-byte tag and a 13-byte nonce. Each device has its own 16-byte key. Pairing creates the key in a later step.

The additional authenticated data (AAD) is header bytes 0 to 19, so every header field except `ttl` is authenticated. `ttl` stays outside so that relays can lower it.

The nonce is 13 bytes.

| Offset | Size | Field | Value |
|---|---|---|---|
| 0 | 1 | direction | `1` for device to bridge, `2` for bridge to device |
| 1 | 4 | `epoch` | Same as the header, little-endian |
| 5 | 4 | `counter` | Same as the header, little-endian |
| 9 | 4 | zero | `00 00 00 00` |

The direction comes from the packet type. One key serves both directions, and the direction byte keeps the two nonce spaces apart.

### Frame checks

A receiver drops a frame when one of these checks fails. The error is the library's `e2m::Error` value.

| Check | Error |
|---|---|
| The frame is shorter than 21 bytes, or a sealed frame is shorter than 29 bytes | `Truncated` |
| The frame is longer than 250 bytes | `TooLarge` |
| `magic` is not `E2` | `BadMagic` |
| `version` is not `1` | `BadVersion` |
| `type` is not in the packet type table | `UnknownType` |
| The frame kind does not match the type | `WrongFraming` |
| The tag does not verify with the key of `origin` | `AuthFailed` |

### Replay protection

A sequence number is the pair (`epoch`, `counter`). Pairs compare by `epoch` first, then by `counter`.

- The receiver keeps the last accepted pair of each sender.
- It accepts a packet only if the packet's pair is greater than the last accepted pair.
- It records the pair only after the tag verifies.
- A sender raises `epoch` at each cold boot and can then start `counter` at 0.

## Packet types

| Value | Name | Direction | Frame kind | Payload |
|---|---|---|---|---|
| 1 | `PairReq` | device to bridge | plain | Defined in a later step |
| 2 | `PairResp` | bridge to device | plain | Defined in a later step |
| 3 | `Describe` | device to bridge | sealed | [Describe](#describe) |
| 4 | `Report` | device to bridge | sealed | [Report](#report) |
| 5 | `Hello` | device to bridge | sealed | Defined in a later step |
| 6 | `Call` | device to bridge | sealed | Defined in a later step |
| 7 | `State` | bridge to device | sealed | Defined in a later step |
| 8 | `Set` | bridge to device | sealed | Defined in a later step |
| 9 | `Ack` | bridge to device | sealed | [Ack](#ack) |

## Payloads

### Describe

A device sends its [encoded description](#description-encoding) in one or more `Describe` packets.

| Field | Type | Value |
|---|---|---|
| `part` | `u8` | 0 to `part_count` - 1 |
| `part_count` | `u8` | 1 to 255 |
| `chunk` | bytes | The next piece of the encoded description, at most 219 bytes |

- Every `Describe` packet of one description carries that description's `desc_hash` in its header.
- The library fills every chunk except the last with 219 bytes. A description can be at most 255 × 219 = 55845 bytes.
- The receiver accepts parts in any order and ignores a part it already has.
- The receiver starts over when `desc_hash` or `part_count` changes.
- When every part is in, the receiver joins the chunks in `part` order. It rejects the result with `HashMismatch` if its description hash differs from `desc_hash`.
- A payload shorter than 2 bytes fails with `Truncated`. A `part_count` of 0, or a `part` not below `part_count`, fails with `BadPart`.

### Description encoding

| Field | Type | Value |
|---|---|---|
| `name` | `str` | Device name |
| `model` | `str` | Device model |
| `sw_version` | `str` | Firmware version |
| `expire_after_s` | `u16` | Seconds until values from this device expire. `0` means they never expire |
| `entity_count` | `u8` | Number of entities |
| entities | | `entity_count` entities |

Each entity has these fields.

| Field | Type | Value |
|---|---|---|
| `id` | `u8` | Unique within the description. Reports refer to the entity by `id` |
| `kind` | `u8` | [Entity kind](#entity-kinds) |
| `key` | `str` | Matches `[a-z0-9_]{1,32}` and is unique within the description. Used in topics and JSON |
| `name` | `str` | Entity name |
| `fields` | `u8` | Field-present mask |
| optional fields | | The fields whose bits are set, in bit order |

| Bit | Field | Encoding |
|---|---|---|
| 0 | `unit` | `str` |
| 1 | `device_class` | `str` |
| 2 | `state_class` | `str` |
| 3 | `entity_category` | `str` |
| 4 | `icon` | `str` |
| 5 | `options` | `u8` count, then count × `str` |
| 6 | `range` | `min` `f32`, `max` `f32`, `step` `f32` |
| 7 | reserved | Must be 0 |

An `options` field with a count of 0 means no options.

### Entity kinds

| Value | Kind | Requires |
|---|---|---|
| 1 | `Sensor` | |
| 2 | `BinarySensor` | |
| 3 | `Event` | At least one option. The options are the event types |
| 4 | `TextSensor` | |
| 5 | `Number` | `range` |
| 6 | `Switch` | |
| 7 | `Select` | At least one option |
| 8 | `Button` | |

### Description validation

A description comes from a device, so the bridge treats it as untrusted. Decoding fails on the first rule that breaks. Encoding applies the same rules.

| Rule | Error |
|---|---|
| The data ends before the last field | `Truncated` |
| Bytes remain after the last entity | `TrailingBytes` |
| A string is longer than 63 bytes | `BadString` |
| `kind` is not in the entity kind table | `UnknownKind` |
| Bit 7 of `fields` is set | `UnknownField` |
| `key` does not match `[a-z0-9_]{1,32}` | `BadKey` |
| Two entities have the same `id` | `DuplicateId` |
| Two entities have the same `key` | `DuplicateKey` |
| An `Event` or `Select` entity has no options | `MissingOptions` |
| A `Number` entity has no `range` | `MissingRange` |
| More than 255 entities or options (encoding only) | `TooLarge` |

### Description hash

`desc_hash` is the CRC-16/CCITT-FALSE of the full encoded description, before it is split into parts.

| Parameter | Value |
|---|---|
| Width | 16 |
| Polynomial | `0x1021` |
| Initial value | `0xFFFF` |
| Reflect input | no |
| Reflect output | no |
| Final XOR | `0x0000` |
| Check value | `0x29B1` for the ASCII bytes `123456789` |

### Report

| Field | Type | Value |
|---|---|---|
| `count` | `u8` | Number of items |
| items | | `count` items |

Each item is `entity_id` `u8`, then `tag` `u8`, then the value.

| Tag | Name | Value bytes | Meaning |
|---|---|---|---|
| 0 | `Unknown` | none | The device has no value now |
| 1 | `Bool` | `u8`, 0 or 1 | Off or on |
| 2 | `I32` | `i32` | Integer |
| 3 | `F32` | `f32` | Number |
| 4 | `Str` | `str` | Text |
| 5 | `Enum` | `u8` | Index into the entity's options. Used for `Select` state and `Event` event types |

- A report fits one sealed payload of 221 bytes. Encoding a larger report fails with `TooLarge`.
- Decoding fails with `UnknownTag` for a tag above 5, and with `BadValue` for a `Bool` byte other than 0 or 1.
- Decoding fails with `Truncated` or `TrailingBytes` when the item list does not end exactly at the end of the payload.

### Ack

| Field | Type | Value |
|---|---|---|
| `in_reply_to` | `u32` | The `counter` of the device packet that this packet answers |
| `flags` | `u8` | Bit field |

| Bit | Flag | Meaning when set |
|---|---|---|
| 0 | `commands_waiting` | The bridge holds commands for the device |
| 1 | `describe_again` | The bridge wants the device to send its description again |
| 2 to 7 | reserved | Sent as 0. Receivers ignore them |

The payload is exactly 5 bytes.

## Home Assistant mapping

### Identifiers

| Name | Format |
|---|---|
| `<mac>` | The MAC address as 12 lowercase hex digits, with no separators, such as `246f28a1b2c3` |
| Device id | `espnow2mqtt_<mac>` |
| Bridge id | `espnow2mqtt_bridge_<mac>`, with the bridge's MAC address |
| Entity unique id | `espnow2mqtt_<mac>_<key>` |

### Topics

| Topic | Direction | Retained | Payload |
|---|---|---|---|
| `homeassistant/device/espnow2mqtt_<mac>/config` | bridge to Home Assistant | yes | [Discovery payload](#discovery-payload) |
| `espnow2mqtt/<mac>/state` | bridge to Home Assistant | no | [State message](#state-and-event-messages) |
| `espnow2mqtt/<mac>/event/<key>` | bridge to Home Assistant | no | [Event message](#state-and-event-messages) |
| `espnow2mqtt/<mac>/set/<key>` | Home Assistant to bridge | no | New value for a control |
| `espnow2mqtt/bridge/availability` | bridge to Home Assistant | yes | `online` or `offline` |

Home Assistant sends its default command payloads. A `number` sends the number as text, a `switch` sends `ON` or `OFF`, a `select` sends the option, and a `button` sends `PRESS`. The bridge handles commands in a later step.

### Discovery payload

The discovery payload uses Home Assistant's device-based discovery, available from Home Assistant 2024.11. It uses full key names, not abbreviations. Strings are JSON-escaped as RFC 8259 requires.

| Key | Value |
|---|---|
| `device` | `identifiers` (a list with the device id), `name`, `model`, `sw_version`, and `via_device` (the bridge id) |
| `origin` | `name` is `espnow2mqtt`, `sw_version` is the library version |
| `availability_topic` | `espnow2mqtt/bridge/availability` |
| `components` | One component per entity, keyed by the entity's `key` |

Each entity kind maps to one platform.

| Kind | `platform` | `state_topic` | `command_topic` | Kind-specific keys | `expire_after` |
|---|---|---|---|---|---|
| `Sensor` | `sensor` | state topic | no | | yes |
| `BinarySensor` | `binary_sensor` | state topic | no | | yes |
| `Event` | `event` | event topic of the entity | no | `event_types` from `options` | no |
| `TextSensor` | `sensor` | state topic | no | | yes |
| `Number` | `number` | state topic | yes | `min`, `max`, `step` from `range` | no |
| `Switch` | `switch` | state topic | yes | | no |
| `Select` | `select` | state topic | yes | `options` from `options` | no |
| `Button` | `button` | none | yes | | no |

Every component has these keys, in this order, when they apply.

| Key | Value | Present |
|---|---|---|
| `platform` | From the kind table | Always |
| `name` | Entity `name` | Always |
| `unique_id` | `espnow2mqtt_<mac>_<key>` | Always |
| `state_topic` | From the kind table | When the kind table names one |
| `value_template` | `{{ value_json['<key>'] }}` | When `state_topic` is the state topic |
| `event_types` | Entity `options` | `Event` |
| `command_topic` | `espnow2mqtt/<mac>/set/<key>` | When the kind table says yes |
| `options` | Entity `options` | `Select` |
| `min`, `max`, `step` | Entity `range` | `Number` |
| `unit_of_measurement` | Entity `unit` | When present |
| `device_class` | Entity `device_class` | When present |
| `state_class` | Entity `state_class` | When present |
| `entity_category` | Entity `entity_category` | When present |
| `icon` | Entity `icon` | When present |
| `expire_after` | `expire_after_s` | When the kind table says yes and `expire_after_s` is above 0 |

- `value_template` uses `value_json['<key>']`, not `value_json.<key>`. The dot form fails for a key that starts with a digit, and it returns a dict method for keys such as `values` or `update`.
- Only the `sensor` and `binary_sensor` platforms accept `expire_after`.
- The optional entity fields pass through unchanged. Home Assistant drops keys that a platform does not support.

### State and event messages

One report becomes at most one state message and one event message per `Event` item. The state message comes first.

The state message goes to `espnow2mqtt/<mac>/state`. It is a JSON object with one key per item. An item is in the object when its entity has a state topic and its tag is not `Unknown`. The bridge sends no state message when no item qualifies.

| Tag | JSON value |
|---|---|
| `Bool` | `"ON"` or `"OFF"` |
| `I32` | Number |
| `F32` | Number, in the shortest form that reads back as the same `f32`. NaN and infinities become `null` |
| `Str` | String |
| `Enum` | The option string at that index |

An event message goes to `espnow2mqtt/<mac>/event/<key>` for each `Event` item with an `Enum` tag. Its payload is `{"event_type":"<option>"}`. An `Event` item with the `Unknown` tag sends nothing.

Items for `Button` entities are ignored. Mapping fails with `UnknownEntity` when an item's `entity_id` is not in the description. It fails with `BadValue` when an `Enum` index is outside the options, or when an `Event` item has a tag other than `Enum` or `Unknown`.

Example for a report with a temperature of 21.5, motion on, and the `double` event of a button:

```
espnow2mqtt/246f28a1b2c3/state         {"temperature":21.5,"motion":"ON"}
espnow2mqtt/246f28a1b2c3/event/button  {"event_type":"double"}
```
