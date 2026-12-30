# Protocol reference

This page defines version 1 of the espnow2mqtt packet format and the mapping from device descriptions to Home Assistant MQTT discovery. The C++ library in `lib/espnow2mqtt` implements both sides. [Design](design.md) explains the reasons behind it.

## Conventions

- Multi-byte integers are little-endian.
- `i32` is two's complement. `f32` is an IEEE 754 binary32 value, little-endian.
- `str` is a `u8` length followed by that many bytes. The length is 0 to 63. The bytes are UTF-8, and receivers check only the length.
- `seq` is a sequence number, an `epoch` `u32` followed by a `counter` `u32`.
- A frame is one ESP-NOW v1 frame of at most 250 bytes. Only a `Block` can be longer, if the device [asked for that](#long-and-fast): up to 1042 bytes, in an ESP-NOW v2 frame.

## Frames

### Header

Every frame starts with a 25-byte header.

| Offset | Size | Field | Type | Value |
|---|---|---|---|---|
| 0 | 2 | `magic` | bytes | `E2` (`0x45 0x32`) |
| 2 | 1 | `version` | `u8` | `1` |
| 3 | 1 | `type` | `u8` | [Packet type](#packet-types) |
| 4 | 6 | `origin` | bytes | MAC address of the node that created the packet. Relays don't change it |
| 10 | 4 | `epoch` | `u32` | Sender's boot count |
| 14 | 4 | `counter` | `u32` | Sender's packet count within the epoch |
| 18 | 4 | `peer_epoch` | `u32` | The newest epoch that the sender knows of the receiver, or 0 if it knows none |
| 22 | 2 | `desc_hash` | `u16` | [Description hash](#description-hash) of the device |
| 24 | 1 | `ttl`, `tries` | `u8` | Low 3 bits: hops left, which relays lower. The next bit, `0x08`: the frame was sent in [Long Range mode](#long-range-mode). High 4 bits: how often the device has already sent this packet, at most 15. In a `Block` through a relay, they are the [rate for the relay](#relays-and-updates) |

In a packet from the bridge, `origin` is the bridge's MAC address, and `epoch` and `counter` are the bridge's own. `peer_epoch` is the epoch of the packet that it answers. `desc_hash` is the hash of the description that the bridge has stored for the device, or 0 if it has none. `ttl` is 2 in every new packet. `tries` is 0 in a packet from the bridge.

### Frame kinds

| Kind | Layout | Payload size | Used by |
|---|---|---|---|
| Sealed | header (25) \| ciphertext (n) \| tag (8) | 0 to 217 bytes | Every type except the four for pairing |
| Plain | header (25) \| payload (n) | 0 to 225 bytes | `PairReq`, `PairResp`, `CodePairReq` and `CodePairResp` |

The ciphertext is as long as the payload.

### Encryption

Sealed frames use AES-128-CCM as defined in RFC 3610, with an 8-byte tag and a 13-byte nonce. Each device has its own 16-byte key. [Pairing](#pairing) creates it.

The additional authenticated data (AAD) is header bytes 0 to 23, so every header field except the byte with `ttl` and `tries` is authenticated. That byte stays outside so that relays can change it, and so that a resent packet doesn't have to be sealed again. The bridge uses `tries` only for the [packet loss](#diagnostics-message).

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
| The frame is shorter than 25 bytes, or a sealed frame is shorter than 33 bytes | `Truncated` |
| The frame is longer than 250 bytes, or a `Block` longer than 1042 bytes | `TooLarge` |
| `magic` is not `E2` | `BadMagic` |
| `version` is not `1` | `BadVersion` |
| `type` is not in the packet type table | `UnknownType` |
| The frame kind does not match the type | `WrongFraming` |
| The tag does not verify with the key of `origin` | `AuthFailed` |

The bridge then makes these checks, in this order. A frame that fails one of them publishes nothing and doesn't change the last accepted number.

| Check | Error | Answer |
|---|---|---|
| `type` is a bridge-to-device type | `WrongDirection` | none |
| MQTT is disconnected, except for [what the bridge can use then](#without-mqtt) | `Offline` | none, or `Ack` with `resync` |
| The bridge booted less than 3 seconds ago | `JustBooted` | none |
| `origin` is not a device that the bridge knows | `UnknownDevice` | none |
| The tag does not verify | `AuthFailed` | none |
| `peer_epoch` is from another boot, or too old for any packet | `OtherEpoch` | `Ack` with `resync` |
| The sequence number is lower than the last accepted one | `Replayed` | none |
| `peer_epoch` is too old [for what the packet has](#freshness) | `OtherEpoch` | `Ack` with `resync` |

A packet with the last accepted number is a copy. The bridge only answers it again, so the last check doesn't apply to it.

A device uses a sealed packet only if all of these are true.

- The tag verifies with the key of its bridge.
- `peer_epoch` is the device's own epoch.
- `in_reply_to` is the counter of the request that the device waits for, or the `nudge` flag is set.

## Sequence numbers

A sequence number is the pair (`epoch`, `counter`). Pairs compare by `epoch` first, then by `counter`. A pair is also the only changing part of the nonce, so no pair may ever seal two different contents.

- Each side raises its `epoch` at every boot. It commits the new value to flash before it seals the first packet.
- The bridge also raises its `epoch` while it runs, and starts its `counter` at 0 again. Its flash has the highest epoch that it may use. It reserves 256 at a time, and the next boot starts above all of them.
- A device that wakes from deep sleep keeps its `epoch` and continues its `counter` from RTC memory. It clears the copy in RTC memory before it seals anything. If the copy is missing or damaged, the device treats the wake as a boot.
- The bridge has one `counter` for all devices. Each packet that it sends gets the next value, also when it answers a resent packet.
- A counter never wraps. When it reaches 4294967295, sending fails with `OutOfCounters` until the next boot raises `epoch`.

### Freshness

`peer_epoch` proves that a packet was made for the current boot of its receiver.

1. A device sends a packet with the last bridge epoch that it knows, or 0.
2. If that epoch is not one of the bridge's current boot, or is too old, the bridge doesn't use the packet. It answers with `resync`. If its own epoch is 3 seconds old or older, it raises it first, so the device has at least 3 seconds for its next try.
3. The device takes the bridge's epoch from the header of that answer. It sends the same content again with a new `counter`.

A device takes the bridge's epoch only from a packet that passes the checks above. It never takes it from a plain packet. It takes it from every answer, also from one without `resync`.

A packet was sealed after the epoch in it began. So the age of that epoch is a limit for the age of the packet, however long somebody held it back:

| Packet | Age of the epoch in it |
|---|---|
| `Call`, and `Report` with a value of any entity that is not a `Sensor`, or with one that passes a limit of a [link](#links) | at most 6 seconds |
| `Picture` | at most 6 seconds |
| Any packet except `Describe` of a device with a presence entity | at most 6 seconds |
| Any packet of a device that [another bridge has](#owner-of-a-device) | at most 6 seconds |
| All others | at most 1 hour |

For the last row, the bridge raises its epoch every 30 minutes and then drops the ones that began more than one step earlier.

### Replay protection

The bridge keeps the last accepted pair of each device in RAM. It accepts a packet only if the pair is greater. It records the pair after the tag and `peer_epoch` are verified, even if the payload then turns out to be invalid. Everything that it accepts was made during its current boot, so it doesn't save the pair to flash.

### Requests and answers

A device has one request in the air at a time. The bridge answers each packet that it accepts.

- A device that gets no answer resends the same packet. Only `tries` differs.
- When the pair equals the last accepted one, the bridge treats the packet as resent. It publishes nothing, computes the answer again, and sends it with a new `counter`.
- If the payload was invalid, the bridge doesn't answer, and it doesn't answer the resent packet either.
- A device sends the same content with a new sequence number only after an answer with `resync` or `describe_again`. Those say that the bridge did not use it. At the sixth such answer in a row, the device gives up.
- A listening device waits 250 ms after an answer to a `Report` before it sends another one that has only values of `Sensor` and `TextSensor` entities. The newest value of each goes out then. Anything else goes out at once, and takes the waiting values along. A sleeping device never waits. The bridge doesn't check this.
- A device stops resending a packet 3 seconds after it first sent it, and ignores answers that come later. A bridge stays silent for the first 3 seconds after its boot. So a rebooted bridge never answers `resync` to a packet that it may have used before the reboot.

### What a lost packet means

| Case | Events and calls | Values |
|---|---|---|
| The device got the answer | Published exactly once | Published |
| The device gave up, or crashed before the answer | Published once or never. The device can't tell which | The newest one goes out with the next report |
| The bridge rebooted before it answered | Published once or never | The newest one goes out with the next report |

"Published" means handed to the MQTT client. If the MQTT connection has died and the bridge hasn't noticed yet, an event or a call gets lost there. The bridge [publishes values again](#topics) after it reconnects.

### Finding the bridge

ESP-NOW works on one Wi-Fi channel at a time, and the bridge uses the channel of its router. A device does this for each request.

1. It sends the frame four times on the channel where the bridge last answered. It waits 50, 60, 80 and 100 ms for the answer.
2. A chip that can lower its [transmit power](#transmit-power) does the same again with the other power.
3. It then tries every channel in the order 1, 6, 11, 2, 3, 4, 5, 7, 8, 9, 10, 12, 13. It sends the frame twice per channel and waits 40 ms each time. It goes through the list twice. After an answer in the last 10 seconds, it stays on the known channel for another second first, and sends the frame there every 100 ms. Then it goes through the list only once. The bridge is most likely still there, but busy. A [relay](#relays) that searches elsewhere would leave the devices behind it alone.
4. It gives up. This is about 2.7 seconds after the first try, or 2.4 seconds without step 2.

It sends the first frame to the bridge's MAC address and the second one as a broadcast, and so on in turn. After an answer through a [relay](#relays), it begins with the broadcast instead, because relays can hear only broadcasts. It goes on like that until eight answers in a row came from the bridge's own radio, or until one of those took more than one frame. It remembers that in deep sleep. For a `Fetch`, only the last answer counts. An ESP8266 sends every frame as a broadcast.

After a failed search, a device that sleeps skips steps 2 and 3 for its next 1, 3 or 7 requests, so that a missing bridge doesn't empty the battery. A listening device tries again by itself after 4, 8 and then every 16 seconds.

A device that goes to sleep with values that no bridge has accepted wakes again after a minute at most. The time doubles with each such sleep in a row. It never gets longer than the device wanted, and a sleep without a time stays without one. The bridge knows nothing of this.

### Transmit power

Some boards distort their own signal at full power, and nobody understands it. A device on an ESP32 has two powers for that: full power, which is about 20 dBm, and low power, which is 8.5 dBm. Low power costs range, so the device uses it only after it was needed several times:

- It counts how often low power won. That is when the bridge answers in step 2 of the search, at low power, after four frames at full power had no answer.
- The bridge's answer to one of the first two frames at full power takes one win away.
- With 3 wins, low power becomes the usual one, and full power the other one. An answer at full power then takes one win away, and full power is the usual one again.

Step 3 uses the usual power. If the last search failed too, the second round uses the other power. The count survives deep sleep, but not a reset.

A bridge on a USB or a network cable has the same two powers, and learns from what the radio of the receiver confirms. When it gets no confirmation for the last frame of an answer, it sends that frame once more with the other power, if it answers a request to pair or a packet with `tries` above 0. Each confirmation of the other power counts for it, and each one of the usual power against it. With 3 more, the other power becomes the usual one. The bridge keeps that in its flash until it gets another channel, where it starts with full power again. On Wi-Fi, a bridge finds its power when it joins the network.

### Long Range mode

This is Espressif's own radio mode, which is slower and reaches farther. An ESP8266 and an ESP32-C2 don't have it. A radio hears it only if it is turned on there, and then hears the normal mode too. A device uses it only if its firmware asks for it, and a bridge hears it only if somebody turned it on. All frames in this mode are at 250 kbit/s, and have the bit `0x08` in the last header byte, because the receiver can't ask its radio for the mode. The others are in the normal mode, which is 802.11b.

- **The bridge answers in the mode of the packet.** For a nudge, it takes the mode of the last frame that it accepted from that radio.
- **The device stays in the mode of the last answer.** If its four frames, and those with the other [power](#transmit-power), get no answer, it sends four more in the other mode before it tries other channels. The two rounds over the channels take turns: the first one is in the mode that it used, the second one in the other.
- After pairing, and after every 32 answers in the normal mode, it sends the first frame of one packet in Long Range mode, because somebody may have turned it on for the bridge since.
- Pairing is always in the normal mode, so it only works near the bridge.
- **A relay uses its own mode towards the bridge.** For an answer, it uses the mode in which it last heard a frame of the device. So each part of the way can have another mode.
- While a device uses this mode, an update sends only [single packets](#long-and-fast), of at most 250 bytes.

## Relays

A relay is a paired device that also passes on frames of others. For each frame that arrives and that its own key doesn't open, it makes these checks, in this order. It drops the frame if one is true.

1. `ttl` is 0, or `origin` is the relay itself.
2. The type is one of the four for pairing.
3. The frame is an answer, another radio than the bridge sent it, and the relay is *direct*. A relay is direct if the last answer to one of its own packets came from the bridge's own radio.
4. The frame is longer than 250 bytes, and isn't for a device that has [asked it for data](#relays-and-updates) without another relay in between.
5. It passed on a frame with the same `tag` and the same `tries` less than 50 ms ago.

It then sends the frame with a `ttl` that is one lower, and at most 1. All other bytes stay.

| Frame | Goes to |
|---|---|
| Device to bridge | The bridge's MAC address if the relay is direct, otherwise broadcast |
| Bridge to device | Broadcast, except for the [data of a firmware](#relays-and-updates) |

The bridge sends an answer to the radio that the packet came from, and a nudge to the one that the last accepted packet came from. It answers each copy of a packet, also when copies come through several relays, unless somebody chose the [connection](#connections) of the device. During an update, all answers take [one path](#update-path) instead.

A relay changes nothing about the checks of the bridge and the device. Both ignore from which radio a frame came, except that a device takes from it whether it needs a relay.

## Packet types

| Value | Name | Direction | Frame kind | Payload |
|---|---|---|---|---|
| 1 | `PairReq` | device to bridge | plain | [PairReq](#pairreq) |
| 2 | `PairResp` | bridge to device | plain | [PairResp](#pairresp) |
| 3 | `Describe` | device to bridge | sealed | [Describe](#describe) |
| 4 | `Report` | device to bridge | sealed | [Report](#report) |
| 5 | `Hello` | device to bridge | sealed | [Hello](#hello) |
| 6 | `Call` | device to bridge | sealed | [Call](#call) |
| 7 | `State` | bridge to device | sealed | [State](#state) |
| 8 | `Set` | bridge to device | sealed | [Set](#set) |
| 9 | `Ack` | bridge to device | sealed | [Ack](#ack) |
| 10 | `Fetch` | device to bridge | sealed | [Fetch](#fetch) |
| 11 | `Block` | bridge to device | sealed | [Block](#block) |
| 12 | `Picture` | device to bridge | sealed | [Picture](#picture) |
| 13 | `CodePairReq` | device to bridge | plain | [CodePairReq](#codepairreq) |
| 14 | `CodePairResp` | bridge to device | plain | [CodePairResp](#codepairresp) |

A payload must end exactly where its last field ends. Decoding fails with `Truncated` or `TrailingBytes` otherwise.

## Payloads from the bridge

### Ack

`Ack`, `State`, `Set` and `Block` start with these 5 bytes. An `Ack` has nothing else.

| Field | Type | Value |
|---|---|---|
| `in_reply_to` | `u32` | The `counter` of the device packet that this packet answers. 0 in a nudge |
| `flags` | `u8` | Bit field |

| Bit | Flag | Meaning when set |
|---|---|---|
| 0 | `commands_waiting` | The bridge holds commands for the device. The device sends a `Hello` to get them |
| 1 | `describe_again` | The bridge did not use the packet, because it lacks the matching description |
| 2 | `resync` | The bridge did not use the packet, because `peer_epoch` was too old or from another boot |
| 3 | `nudge` | This packet answers nothing. It asks a listening device for a `Hello` |
| 4 | `forgotten` | The user pressed **Forget device**. The device deletes its key |
| 5 | `update_waiting` | The user wants the device to install a firmware. The device sends a [`Fetch`](#fetch) |
| 6 | `wants_signals` | A relay may add [`signals`](#hello) to its next `Hello`. Bridges since 0.14.0 set it in every answer |
| 7 | `takes_extras` | The next `Hello` may have [`extras`](#hello). Bridges since 0.21.0 set it in every answer |

The bridge sets `describe_again` in its answer to a `Report` or a `Hello` when it has no description for the device, or when the `desc_hash` of the packet differs from the stored hash. The device then sends every part of its description, and after that the packet's content again with a new sequence number. A device acts on the flag and not on the `desc_hash` of the `Ack`, because a real hash can also be 0.

### Nudge

A nudge reaches only a device that said `listening` in its last `Hello`, and only within 3 minutes of its last packet. The bridge sends one when Home Assistant sets a control of the device, or when a state that the device watches changes. It repeats the nudge after 1 second and after 2 more seconds, until a new `Hello` arrives.

A device answers with at most four `Hello`s per second. Up to version 0.47.2 it is two, and up to 0.37.0 one. If it can't send one now, it remembers the nudge and sends the `Hello` later. A replayed nudge costs one `Hello` and has no other effect.

### State

| Field | Type | Value |
|---|---|---|
| prefix | | As in [Ack](#ack) |
| `count` | `u8` | Number of items |
| items | | One per path of the `Hello`, in the same order |

An item is `0` when the bridge has no value yet. It is `1` followed by a `str` when it has one. The packet has only as many items as fit. The device asks again for the others.

- The value of `light.desk` is the state as text, such as `on`.
- The value of `light.desk#brightness` is the attribute as JSON text, such as `128` or `[1, 2]`. A JSON string comes without its quotes and escapes.
- The bridge cuts a value after at most 63 bytes, between two characters.

The bridge subscribes to a path when a device first asks for it, so the first answer is usually "no value yet". The device asks again every 150 ms. When there is still no value after 700 ms, it reports the state as unknown. The bridge keeps the 64 paths that were asked for last.

#### Time

The path `bridge.time` has the time in seconds since 1970, in UTC. It comes from the bridge's own clock and not from a topic of `mqtt_statestream`. The bridge sets this clock when Home Assistant publishes the time, and has no value before that. A change of the time sends no nudge.

An older bridge takes it for the state of an entity, and never has a value.

#### Watched states

The bridge publishes the paths that a device asks for to `espnow2mqtt/<mac>/watch`, as a sorted JSON list such as `["light.desk#brightness","sun.sun"]`. `bridge.time` is not in it. Home Assistant can then offer to share those states. A listening device names all of its paths in each `Hello`, so the list is exact. A device that sleeps names only those that it still lacks, so the bridge adds them up until the device's `epoch` changes. The list has at most 32 paths. It is empty after **Forget device**, and for a listening device that no longer watches anything the payload is empty too.

#### Who may read a state

Home Assistant's integration says in `espnow2mqtt/<mac>/may_read` which paths a device may read, such as `0123456789abcdef light.desk#brightness sun.sun`. The first word is the mark of the device's key, as in its [owner message](#owner-of-a-device). Then come at most 32 paths, each after a space. The bridge has no value for any other path of this device, and sends no nudge when it changes. If the mark is not the one of the key that the device has now, the device may read nothing. `bridge.time` is always allowed.

The integration publishes this for every device as soon as it knows the key, also without any path. Without a message, or with an empty one, a device may read all that is under `statestream`. So a bridge works without the integration, or with an older one. The integration makes the messages empty while Home Assistant has `mqtt_statestream`, because that shares states with all devices, and when somebody removes the integration.

A list stays valid over a reconnect to the broker. If the broker hasn't sent it again when the echo of the bridge's claim arrives, it is gone. A device that has just paired may read nothing until its first list arrives, if another device of the bridge has a list.

### Set

| Field | Type | Value |
|---|---|---|
| prefix | | As in [Ack](#ack) |
| `batch` | `seq` | Id of this batch of commands |
| `count` | `u8` | Number of items |
| items | | As in [Report](#report) |

- The bridge keeps the newest command per entity until the next `Hello`. For an entity with [attributes](#attributes), it [adds a new command to the one that waits](#commands-with-attributes). A [part](#parts) replaces nothing, so several signals or messages can wait. At most 20 parts wait for a device. For another signal, the bridge refuses more with `QueueFull`. For another message, it drops the oldest messages of the entity that aren't in a batch yet. It then freezes them into a batch. The id stays the same in every answer until a `Hello` confirms it, and the batch gets no new items.
- The device saves the id of the batch to flash and then applies the commands. It ignores a batch with the id that it saved last, and confirms it again.
- A `Set` with `commands_waiting` means that more commands follow after this batch.
- When a new description changes the kind, key, options, range or attributes of an entity, the bridge drops the waiting commands for it.
- A command expires after the `expire_after_s` of the description, or after 1 hour if that is 0. A command for a `Lock`, a `Siren`, an `InfraredEmitter`, a `RadioTransmitter`, an `AlarmPanel`, a `Vacuum`, a `LawnMower`, or a `Cover` with the `device_class` `door`, `garage` or `gate`, expires after 60 seconds, so that no door opens, no siren sounds and no blade turns long after somebody asked for it. So does every command for a device that listens, because it normally gets one at once. A command for an entity with the `entity_category` `config` never expires, except for a `Button`, a `Cover`, a `Valve`, a `Lock`, a `Siren`, an `InfraredEmitter`, a `RadioTransmitter`, an `AlarmPanel`, a `Vacuum` or a `LawnMower`. The bridge drops an expired command, also from a frozen batch. The rest of the batch keeps its id.
- Commands live in the bridge's RAM, and a reboot of the bridge drops them. Settings, the ones that never expire, are also in flash until the device confirms them. After a reboot they go out in a batch with a new id, so a device can get a setting twice if its confirm got lost before the reboot.

### Block

The answer to a [`Fetch`](#fetch) for the manifest or for data.

| Field | Type | Value |
|---|---|---|
| prefix | | As in [Ack](#ack) |
| `offset` | `u32` | Where the data belongs in the firmware. With the manifest, the lowest byte is the highest `chunks` that a [`Fetch`](#fetch) can have, and the next byte has the `ways` that the bridge can use. Older bridges say 0 there |
| `data` | bytes | The rest of the payload, at most 200 bytes, or 1000 in a [long frame](#long-and-fast). Empty if the bridge doesn't have it yet |

## Payloads from the device

### Describe

A device sends its [encoded description](#description-encoding) in one or more `Describe` packets.

| Field | Type | Value |
|---|---|---|
| `part` | `u8` | 0 to `part_count` - 1 |
| `part_count` | `u8` | 1 to 255 |
| `chunk` | bytes | The next piece of the encoded description, at most 215 bytes |

- Every `Describe` packet of one description carries that description's `desc_hash` in its header.
- Every chunk except the last holds 215 bytes. A description can be at most 255 × 215 = 54825 bytes.
- The bridge accepts at most 4096 bytes and 64 entities, so that one device can't fill its memory. Each [attribute](#attributes) counts as one more entity. It refuses a larger description with `TooLarge`. It refuses at the first part when `part_count` is above 20, and otherwise at the part that takes the total over 4096 bytes. Before 0.33.0, it accepted at most 2048 bytes, in 10 parts.
- The receiver accepts parts in any order and ignores a part it already has.
- The receiver starts over when `desc_hash` or `part_count` changes.
- When every part is in, the receiver joins the chunks in `part` order. It rejects the result with `HashMismatch` if its description hash differs from `desc_hash`.
- The bridge answers each part with an `Ack`. After the last part, it stores the description and publishes the [discovery message](#discovery-payload). It publishes that message even if the description has not changed.
- If the new description is invalid, the bridge keeps the old one.
- A payload shorter than 2 bytes fails with `Truncated`. A `part_count` of 0, or a `part` not below `part_count`, fails with `BadPart`.

### Description encoding

| Field | Type | Value |
|---|---|---|
| `name` | `str` | Device name |
| `model` | `str` | Device model |
| `sw_version` | `str` | [Firmware version](#firmware-version) |
| `expire_after_s` | `u16` | Seconds until values from this device expire. `0` means they never expire |
| `entity_count` | `u8` | Number of entities |
| entities | | `entity_count` entities |
| `product` | `str` | Only if the device takes [firmware updates](#firmware-updates), or if extras follow. Matches `[a-z0-9_]{1,32}`, or is empty in front of extras |
| `build` | `u32` | Only with `product`. The build number of the firmware, or 0 with an empty `product` |
| extras | | The rest of the description. For each, its type as a `u8`, the number of its bytes as a `u16`, and these bytes. See [Extras of a description](#description-extras) |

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
| 7 | `attributes` | `u8` count, then for each its `attr` `u8` and its options, as in bit 5. See [Attributes](#attributes) |

An `options` field with a count of 0 means no options. A `Sensor` has no options, so its `options` can hold one digit, such as `2`: how many decimals to show. The [discovery message](#discovery-payload) passes it on.

#### Extras of a description {#description-extras}

`extras` has room for the fields that later versions add.

- The bridge skips an extra with a type below 128 that it doesn't know. The device works then, without what that field is for.
- The bridge refuses a description with an extra from type 128 on that it doesn't know, with `Unsupported`. Those are for a field that a device can't do without.

A bridge before 0.32.0 refuses every extra with `TrailingBytes`. So a device sends an extra only for something that its user has set, and never one for all devices. The guide of what the field is for says which bridge it needs.

| Type | Name | Bytes |
|---|---|---|
| 1 | `hints` | For each entity with hints, its `id` as a `u8` and its hints as a `u8` |
| 2 | `area` | The name of the area where the device is, such as `Kitchen`, as UTF-8 with up to 63 bytes and without a length in front. The bridge leaves out one that is longer. Bridges since 0.37.0 know it |

A hint says how Home Assistant shows an entity. The [discovery message](#discovery-payload) passes it on. The bridge ignores a hint that doesn't fit the kind of the entity, or that it doesn't know.

| Bit | Hint | Kind |
|---|---|---|
| 0 | The text is a password, so Home Assistant shows dots | `Text` |
| 1 | The entity is off until the user enables it | Every kind |
| 2 | Show a field to type in | `Number` |
| 3 | Show a slider | `Number` |
| 4 | The device can't know the state for sure | `Switch` |
| 5 | The light obeys `Flash`. This one is more than looks: without it, the bridge refuses the command | `Light` |

#### Firmware version

The device library adds its own version to that of the firmware, such as `1.2.0 (espnow2mqtt 0.8.1)`, or only `espnow2mqtt 0.8.1` if the firmware has none. In ESPHome, the version of the firmware is that of the `project`, or else `ESPHome 2026.12.2`. If the text would be longer than 63 bytes, the library leaves its version out. The bridge passes the text on as it is, except in the [update message](#update-message), where it leaves out the library.

This is not a field of its own, because bridges before 0.32.0 refuse a description with bytes that they don't know.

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
| 9 | `Light` | `range` in mireds, if it has `ColorTemp` |
| 10 | `Cover` | |
| 11 | `Valve` | |
| 12 | `Lock` | |
| 13 | `Fan` | `range`, if it has `Speed`. Only `max` counts |
| 14 | `Climate` | The attribute `Mode`, and `range` for the target temperatures |
| 15 | `Text` | |
| 16 | `Tag` | |
| 17 | `Siren` | |
| 18 | `Humidifier` | The attribute `TargetHumidity`, and `range` for it within 0 to 100. The `device_class` `dehumidifier` makes it one |
| 19 | `Date` | |
| 20 | `Time` | |
| 21 | `DateTime` | |
| 22 | `WaterHeater` | The attribute `Mode`, and `range` if it has a target temperature |
| 23 | `InfraredEmitter` | |
| 24 | `InfraredReceiver` | |
| 25 | `AlarmPanel` | At least one option, only from the list below |
| 26 | `Notify` | |
| 27 | `Presence` | `range`. Only `max` counts, from 10 to 604800 |
| 28 | `Vacuum` | The attribute `Task` |
| 29 | `LawnMower` | The attribute `Task` |
| 30 | `Picture` | |
| 31 | `Action` | Its options name its values, each as `name:type` |
| 32 | `RadioTransmitter` | `range` in kHz if it can't use every frequency, from more than 0 to 4290000 |
| 33 | `RadioReceiver` | The same |

The kinds 9 to 15 came after version 0.3.1, 16 came with 0.10.0, those from 17 to 30 came after it, 31 came after 0.34.0, and 32 and 33 came after 0.43.1. An older bridge refuses a description that has one with `UnknownKind`. All other descriptions have the same bytes as before.

A `Tag` is a scanner for tags. Like an `Event`, it has no state, and each scan is reported once. The same goes for the [signals](#signals) of an `InfraredReceiver`. An `InfraredEmitter` has no state either. A `RadioReceiver` and a `RadioTransmitter` are the same for [radio signals](#radio-signals).

The options of an `AlarmPanel` say what it can do: `arm_home`, `arm_away`, `arm_night`, `arm_vacation`, `arm_custom_bypass` and `trigger`. It can always be disarmed. The option `code` means that disarming needs a code of digits, `code_text` a code of any characters, and `code_to_arm` that arming needs it, too. The description never has the code itself.

A `Notify` gets [messages](#messages) and has no state.

An `Action` runs something on the device with the [values](#values-of-an-action) that Home Assistant gives it. It has no state, and Home Assistant gets no entity for it. Each of its options names a value and its type with a colon between them, such as `line:string`. The name has letters from `a` to `z` in either case, digits and `_`. The type is `bool`, `int`, `float` or `string`. An `Action` without options takes any values.

A `Presence` says that the bridge should tell Home Assistant if the device is near. The device never reports a value for it. The `max` of its `range` is for how many seconds the device can be silent before it is away. Only the first one of a device counts. See [Presence](#presence).

The `range` of a `Text` is its length in bytes, 0 to 63. The `unit` `°F` makes a `Climate` or a `WaterHeater` use Fahrenheit. Without it, its temperatures are in Celsius.

### Attributes

The kinds 9 to 14, 17, 18, 22, 28 and 29 have several values at once, such as the brightness and the color of a light. Each is a number. The description lists those that the entity has, except for the ones marked with *, which it always has.

| Value | Attribute | Kinds | Number | Name in MQTT | In commands |
|---|---|---|---|---|---|
| 1 | `On` * | `Light`, `Fan`, `Siren`, `Humidifier` | 0 or 1 | `state` | yes |
| 1 | `On` | `WaterHeater` | 0 or 1. Listed if it can go on and off. Never in a report, because the `Mode` says it | `power` | only there |
| 2 | `Brightness` | `Light` | 0 to 255 | `brightness` | yes |
| 3 | `ColorTemp` | `Light` | Mireds, 0 to 1000 | `color_temp` | yes |
| 4 | `Color` | `Light` | `0xRRGGBB` | `color` | yes |
| 5 | `Effect` | `Light` | Index into its options | `effect` | yes |
| 6 | `Transition` | `Light` | Seconds | `transition` | only there |
| 7 | `Position` | `Cover`, `Valve` | 0 is closed, 100 is open | `position` | yes |
| 8 | `Tilt` | `Cover` | 0 to 100 | `tilt` | yes |
| 9 | `Motion` | `Cover`, `Valve` | 0 stopped, 1 opening, 2 closing | `state` | only 0, which stops it |
| 10 | `Lock` * | `Lock` | 0 locked, 1 unlocked, 2 locking, 3 unlocking, 4 jammed, 5 opening, 6 open | `state` | only 0 and 1 |
| 11 | `Latch` | `Lock` | 1 opens the door | | only there |
| 12 | `Speed` | `Fan` | 0 to `max` of the range, at least 2 | `speed` | yes |
| 13 | `Oscillating` | `Fan` | 0 or 1 | `oscillating` | yes |
| 14 | `Direction` | `Fan` | 0 forward, 1 reverse | `direction` | yes |
| 15 | `Preset` | `Fan`, `Climate` | Index into its options, or -1 for none | `preset` | yes |
| 16 | `Mode` | `Climate`, `Humidifier`, `WaterHeater` | Index into its options | `mode` | yes |
| 17 | `Action` | `Climate` | 0 off, 1 idle, 2 heating, 3 cooling, 4 drying, 5 fan, 6 preheating, 7 defrosting | `action` | no |
| 17 | `Action` | `Humidifier` | 0 off, 1 idle, 2 humidifying, 3 drying | `action` | no |
| 17 | `Action` * | `Vacuum`, `LawnMower` | 0 cleaning or mowing, 1 docked, 2 paused, 3 idle, 4 returning, 5 error | `state` | no |
| 18 | `CurrentTemperature` | `Climate`, `WaterHeater` | | `current_temperature` | no |
| 19 | `TargetTemperature` | `Climate`, `WaterHeater` | | `temperature` | yes |
| 20 | `TargetLow` | `Climate` | | `temperature_low` | yes |
| 21 | `TargetHigh` | `Climate` | | `temperature_high` | yes |
| 22 | `FanMode` | `Climate` | Index into its options | `fan_mode` | yes |
| 22 | `FanMode` | `Vacuum` | Index into its options | `fan_speed` | yes |
| 23 | `SwingMode` | `Climate` | Index into its options | `swing_mode` | yes |
| 24 | `CurrentHumidity` | `Climate`, `Humidifier` | Percent | `current_humidity` | no |
| 25 | `Tone` | `Siren` | Index into its options, which can't be whole numbers | `tone` | yes |
| 26 | `Volume` | `Siren` | 0 to 100 | `volume` | yes |
| 27 | `Duration` | `Siren` | Seconds, 0 to 86400. The device turns itself off after them. Never in a report | `duration` | only there |
| 28 | `TargetHumidity` | `Climate`, `Humidifier` | Percent, a whole number | `humidity` | yes |
| 29 | `Task` | `Vacuum`, `LawnMower` | Index into its options. Never in a report | `task` | only there |
| 30 | `Flash` | `Light` | Seconds, 0 to 86400. The light does what the command says for so long, and then what it did before. Never listed, because older bridges refuse that: [hint 5](#description-extras) says it | `flash` | only there |

- The options of the `Mode` of a `Climate` are some of `off`, `auto`, `heat`, `cool`, `heat_cool`, `dry` and `fan_only`. The other options are free text, but `none` and `None` can't be a `Preset` or a `Mode`.
- The options of the `Mode` of a `WaterHeater` are some of `off`, `eco`, `electric`, `gas`, `heat_pump`, `high_demand` and `performance`, or `on` if it has no modes.
- The options of a `Task` are some of `start`, `pause`, `stop` and `dock`, and for a `Vacuum` also `clean_spot` and `locate`. The `FanMode` of a `Vacuum` can't have the name of a [command](#commands-with-attributes) such as `START`.
- A `Climate` with `TargetHumidity` has no range for it. Home Assistant offers 30 to 99, and the device uses the nearest value that it can.
- A `Cover` or a `Valve` without `Position` still reports 0 or 100, and takes 0 and 100 as a command. It lists `Motion` if it can stop.

### Description validation

A description comes from a device, so the bridge treats it as untrusted. Decoding fails on the first rule that breaks. Encoding applies the same rules.

| Rule | Error |
|---|---|
| The data ends before the last field | `Truncated` |
| An empty `product` has a `build` that is not 0, or no extra behind it | `TrailingBytes` |
| An extra has a type from 128 on. The bridge knows none of them yet | `Unsupported` |
| A string is longer than 63 bytes | `BadString` |
| `kind` is not in the entity kind table | `UnknownKind` |
| `key` does not match `[a-z0-9_]{1,32}` | `BadKey` |
| Two entities have the same `id` | `DuplicateId` |
| Two entities have the same `key` | `DuplicateKey` |
| An `Event`, `Select` or `AlarmPanel` entity has no options, a `Climate` or `WaterHeater` entity has no `Mode`, a `Vacuum` or `LawnMower` entity has no `Task`, or an attribute that needs options has none | `MissingOptions` |
| A `Number` entity has no `range`, or the range of an entity with attributes, of a `Text` or of a `Presence` is missing or makes no sense | `MissingRange` |
| An entity has an attribute twice or one that its kind doesn't have, or an option that it can't have, or a `Humidifier` has no `TargetHumidity`, or an option of an `Action` is not a name and a type | `BadAttribute` |
| More than 255 entities or options (encoding only) | `TooLarge` |

The bridge and the device library check two more rules before they use a description.

| Rule | Error |
|---|---|
| Longer than 4096 bytes, or more than 64 entities and attributes | `TooLarge` |
| A `key` starts with `e2m_`. The library uses those for its [own entities](#entities-that-the-bridge-adds) | `ReservedKey` |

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
| 4 | `Str` | `str` | Text. For a `Tag`, the id of the tag, which can't be empty. For a `Date`, a `Time` and a `DateTime`, see below |
| 5 | `Enum` | `u8` | Index into the entity's options. Used for `Select` state and `Event` event types. For an `AlarmPanel`, it is the state: 0 disarmed, 1 armed home, 2 armed away, 3 armed night, 4 armed vacation, 5 armed custom bypass, 6 pending, 7 arming, 8 disarming, 9 triggered |
| 6 | `Attributes` | `u8` count, then for each its `attr` `u8` and its value `f32` | The [attributes](#attributes) of the kinds 9 to 14, 17, 18 and 22, which take only this tag and `Unknown` |
| 7 | `Part` | `index` `u8`, `count` `u8`, `size` `u8`, then `size` bytes | A [part](#parts) of something that can be too long for one packet, or all of it. Used for the kinds 23, 24 and 26, which take only this tag |

- In a report, `Attributes` are the whole state of the entity: what is missing is unknown. In a [`Set`](#set), they are only what changes.
- A `Date` is a text such as `2026-12-25`, from 1970 on. A `Time` is `07:30:00`. A `DateTime` is `2026-12-25T07:30:00Z`, always in UTC. They take only `Str` and `Unknown`, and any other text fails with `BadValue`.
- A report fits one sealed payload of 217 bytes. Encoding a larger report fails with `TooLarge`.
- Decoding fails with `UnknownTag` for a tag above 7, and with `BadValue` for a `Bool` byte other than 0 or 1.

#### Parts

A content of 1 to 1980 bytes is split into parts of 198 bytes, and the last one has the rest. `index` starts at 0, and `count` is at most 10. A `Part` with other numbers or without data fails with `BadPart`.

The parts of a content travel in order, and nothing else for the same direction gets between them. A part with the `index` 0 starts a new content. If a part is missing, or its `count` is above 10 or not that of the first part, the receiver drops the content and waits for the next `index` 0. The bridge and the device put a content together before they use it.

#### Signals

The content for an `InfraredEmitter` and an `InfraredReceiver` is a list of numbers. Each number has 7 bits a byte, the lowest first, and all of its bytes but the last have the highest bit set.

1. The frequency of the light in Hz, at most 1000000, or 0 if it isn't known. A receiver doesn't know it.
2. The times in microseconds, each from 1 to 1000000. The light is on for the first one, off for the second, and so on.

A television's signal has about 70 times and fits one packet. That of an air conditioner can have several hundred.

#### Radio signals

The content for a `RadioTransmitter` and a `RadioReceiver`:

| Field | Type | Value |
|---|---|---|
| `modulation` | `u8` | 0: the radio wave is on or off. Any other value fails with `BadValue` |
| `times` | `u8` | How many times to send the signal, one right after the other. At least 1, and always 1 from a receiver |
| `frequency` | number | In Hz, or 0 if it isn't known. A transmitter always gets one |
| times | numbers | In microseconds, each from 1 to 1000000. The radio wave is on for the first one, off for the second, and so on |

The numbers have 7 bits a byte, as those of [signals](#signals).

A receiver on 433 MHz hears noise and the neighbors all the time. So a device sends only a signal with at least 16 times. The same signal again within 250 ms is the same press of a button, and the device leaves it out. It sends at most 12 parts in a row, and then one more every 500 ms.

#### Messages

The content for a `Notify` is the text of a message in UTF-8. The bridge cuts a longer one after the last whole character that fits.

#### Values of an action

The content for an `Action` is a JSON object in UTF-8, as it came over MQTT, such as `{"line": "Hello", "seconds": 5}`. Each value is `true`, `false`, a number or a text. An object can have up to 16 values, and no name twice.

The bridge passes it on only if each value that the entity names is there with its type, and no other value is. An `int` is a whole number from -2147483648 to 2147483647. The device checks the same, because it can't know what the bridge checked.

The bridge publishes the actions of a device to `espnow2mqtt/<mac>/actions`, each with the names and types of its values, such as `{"show":{"line":"string","seconds":"int"},"beep":{}}`. So Home Assistant's integration can offer them, although no entity stands for them. A device without actions has no such topic, and the bridge clears it when the last action goes.

### Hello

| Field | Type | Value |
|---|---|---|
| `flags` | `u8` | Bit 0 `listening`: the radio stays on. Bit 1 `has_confirm`. Bit 2 `has_signals`. Bit 3 `has_extras`. The others are 0 |
| `confirm` | `seq` | Id of the last batch that the device applied. Only with `has_confirm` |
| `count` | `u8` | Number of paths |
| paths | | `count` × `str` |
| `signals` | `u8` | Number of devices that a relay heard. Only with `has_signals` |
| signals | | For each, its MAC address and its signal in dBm as an `i8`, 7 bytes together. Only with `has_signals` |
| extras | | The rest of the payload. For each, its type as a `u8`, the number of its bytes as a `u8`, and these bytes. Only with `has_extras` |

A path is `<domain>.<object>` for the state of a Home Assistant entity, or `<domain>.<object>#<attribute>` for one of its attributes. Each of the three parts matches `[a-z0-9_]+`, and the attribute can't be `state`. Anything else fails with `BadPath`. A path can therefore never contain an MQTT wildcard or a slash.

The bridge first removes the batch that `confirm` names. It then answers with the first of these that applies.

1. `Ack` with `describe_again`, if the description doesn't match. It then ignores the rest of the `Hello`.
2. `Set`, if commands wait.
3. `State`, if the `Hello` has paths.
4. `Ack`.

The bridge watches the paths of a listening device's last `Hello`. Every `Hello` of such a device therefore has all of its paths, with those that it has no answer for first. A listening device sends a `Hello` at least every 60 seconds. The library sends one after 50.

A [relay](#relays) says in `signals` how well it hears other devices. It names a device if a sealed packet of it came from the device's own radio, and not from another relay, since the last `Hello`. It leaves out what doesn't fit next to the paths. A bridge from before 0.14.0 refuses a `Hello` with signals, so a relay sends them only if `wants_signals` was set in the last answer that it got. The bridge ignores devices that it doesn't know.

`extras` has room for what later versions add. The bridge skips a type that it doesn't know, and bytes behind those that it knows. Older bridges refuse a `Hello` with extras, so a device sends them only if `takes_extras` was set in the last answer that it got.

| Type | Bytes | Meaning |
|---|---|---|
| 1 | MAC address of a device, MAC address of a relay | This relay passed on a packet of the device to the bridge since the last `Hello`, and got it from that other relay |
| 2 | None | This relay can [pass on long frames](#relays-and-updates) |
| 3 | `u8` | Why the device started: 1 power, 2 reset, 3 restart by its program, 4 crash, 5 watchdog, 6 brownout, 7 another reason |
| 4 | `u32`, `u32` | How often the device has woken from deep sleep since it got power, and for how many milliseconds it was awake in all of these wakes |
| 5 | `u8`, then 1 to 120 bytes | A line of the device's log: 1 for an error or 2 for a warning, and its text in UTF-8. Once for each line |
| 6 | None | This device is a relay. Relays up to version 0.48.0 don't say it |

A device says type 3 once after a start that was not a wake from deep sleep. With `takes_extras` in an answer, it sends a `Hello` for it right away, and it says it again in every `Hello` until the bridge has answered one. A device that sleeps keeps it over its sleeps until then. Such a device says none of 1, 2 and 6, because a reset button is how somebody wakes it by hand, and a timer that cuts its power starts it for every report. The bridge takes a number that it doesn't know as 7. If a `Hello` has no room for it, the device drops it.

A device that sleeps often needs no `Hello`. With `takes_extras` in an answer, it sends one in the same wake to say type 4, after 1, 2, 4 and 8 wakes, and then after every 16. It names only the wakes that are over. The time counts from the start of its program, so the start of the chip before that is missing. The time after a reset, such as for pairing, doesn't count.

A device says type 5 for the warnings and errors that its owner would otherwise need a cable for. It keeps the last 4 lines that the bridge doesn't have, and cuts a text after 120 bytes. A line leaves with the next `Hello` that has room for it, and the device forgets it when the bridge has answered that `Hello`. A relay says one line in each `Hello`. The bridge takes a level that it doesn't know as less bad than a warning. It publishes each line as a [log message](#log-message). A bridge without a connection to the MQTT server drops the lines that it gets, and the device doesn't say them again.

- A device that is always on sends no packet for a line, because its next `Hello` is a minute away at most. It doesn't say a line again that the bridge got within the last hour.
- A device that sleeps sends one `Hello` per wake for its lines. Without an answer in this wake, it first sends one without them, to see if the bridge sets `takes_extras`. It remembers the last 3 lines that the bridge has over its sleep, and says none of them again while each wake has it. A line that was missing in a wake counts as new.
- A bridge that doesn't set `takes_extras` gets no lines. The device then treats them as said.

A device that is always on can have a **live log**. It is a `Switch` with the key `live_log` in the device's own description, so it needs nothing new in the protocol. While the switch is on:

- The device says every line with type 5, also those with the levels 3 and 4, and the same line as often as it is written.
- It sends a `Hello` for its lines 250 ms after the last one at the earliest, and not during an update. A relay may say more than one line in a `Hello`.
- It keeps up to 16 lines that the bridge doesn't have. When more arrive, it drops them and counts them. As soon as there is room, it says a line with level 3 and the text `3 lines left out`, with their number.
- The device turns the switch off after 10 minutes, and after every start it is off. It then drops the lines of the levels 3 and 4 that it still has.

### Call

| Field | Type | Value |
|---|---|---|
| `action` | `str` | A Home Assistant action, such as `light.turn_on` |
| `entity_id` | `str` | The target entity, or empty |
| `data` | bytes | The rest of the payload. The JSON text of an object, or empty |

`action` and `entity_id` must match `[a-z0-9_]+\.[a-z0-9_]+`. Anything else fails with `BadAction`. The bridge doesn't check `data`.

A device fires an event in Home Assistant with the `action` `homeassistant.event`, which no action of Home Assistant is called. `entity_id` then has the name of the event, such as `esphome.doorbell`, and `data` has its data. The bridge passes it on like any other call. The Home Assistant integration fires the event if its name starts with `esphome.`, and adds the `device_id` of the device to the data.

The `data` can have templates for Home Assistant to fill in, under the key `data_template`, which no action has as a field. Its value is a list of two objects. The first has the templates, each under the key that its result gets in the data. The second has the variables that the templates can use. An example is `{"title":"Air","data_template":[{"message":"It is {{ humidity }} %"},{"humidity":45.5}]}`. The bridge passes it on as it is. The Home Assistant integration fills the templates in before it runs the action or fires the event. A template sees the variables and no states of Home Assistant, and it has no loops. Its result can't name an entity, a device or an area if the call has no `entity_id`. Without the integration, or with a version before 0.37.0, the action gets `data_template` as a field and fails.

### Fetch

A device sends this after it saw `update_waiting`. See [Firmware updates](#firmware-updates).

| Field | Type | Value |
|---|---|---|
| `step` | `u8` | What the device wants or tells |
| `build` | `u32` | The build number of the firmware, or 0 before the device knows it |
| `value` | `u32` | Depends on `step` |
| `chunks` | `u8` | How many `Block` packets the device wants, only with `Data`. Left out if it is 1 and `ways` is 0 |
| `ways` | `u8` | How they should come, only with `Data`: bit 0 in [long frames](#long-and-fast), bit 1 at a higher rate. Left out if it is 0 |

| `step` | Name | `value` | Answer |
|---|---|---|---|
| 0 | `Manifest` | 0 | `Block` with the manifest |
| 1 | `Data` | The offset of the next byte that the device needs | Up to `chunks` packets of `Block` |
| 2 | `Done` | The [download report](#download-message). 0 from devices before 0.22.0 | `Ack`. The device restarts into the new firmware |
| 3 | `Failed` | The reason, as `e2m::UpdateProblem` | `Ack` |

The bridge answers with a plain `Ack` if it has no firmware for this device now. The device then stops.

### Picture

A piece of a picture from a camera. The device splits a JPEG file into pieces of 200 bytes, and the last one has the rest.

| Field | Type | Value |
|---|---|---|
| `entity_id` | `u8` | An entity of the kind `Picture` |
| `crc` | `u32` | CRC-32 of the whole picture, as in zlib |
| `size` | `u32` | Size of the whole picture, at most 65536 |
| `offset` | `u32` | Where this piece starts |
| `data` | bytes | The rest of the payload, at least 1 byte |

- Decoding fails with `TooLarge` for a larger `size`, and with `BadPart` for a piece that is empty or doesn't fit in `size`.
- The pieces go in order, and each waits for the answer to the last one. A piece without an answer goes again, like any other packet. When the device gives up on one, it drops the picture.
- Everything else that the device has to say goes first, also between two pieces.
- The bridge publishes each piece at once on the [picture topic](#pictures) and keeps nothing. While MQTT is away, it doesn't answer.

## Firmware updates

The firmware is on the MQTT server. The Home Assistant integration or `tools/ota.py` puts it there, the bridge passes it on, and the device checks it.

### Manifest

| Field | Type | Value |
|---|---|---|
| label | 14 bytes | The ASCII text `e2m-firmware-1` |
| `product` | `str` | Matches `[a-z0-9_]{1,32}` |
| `version` | `str` | At most 31 bytes, for people |
| `build` | `u32` | |
| `size` | `u32` | Bytes of the firmware |
| `sha256` | 32 bytes | Of the firmware |
| `signature` | 64 bytes | ECDSA with P-256 and SHA-256 over all fields before it. `r`, then `s`, each 32 bytes, big-endian |

### Firmware of the bridge {#bridge-firmware}

The bridge's own updates don't use the MQTT server. Each file is the firmware as ESP-IDF makes it, then one byte with the size of a manifest, and then that manifest, signed with [the project's key](design.md#updates-of-the-bridge). The `size` and the `sha256` are those of the firmware without the two. The `product` starts with `bridge`, such as `bridge_usb`, and no firmware for a device has such a name with this key. The `build` of version 1.2.3 is 1002003.

### Steps

1. The bridge subscribes to the manifest of each `product` that its devices named. If its `build` is higher than the device's, Home Assistant shows an update.
2. The user installs it. The bridge sets `update_waiting` in its answers and nudges the device.
3. The device sends `Fetch` with `Manifest`. It refuses the manifest if the product differs, if the build is not higher than its own, or if the signature doesn't fit the public key in its firmware.
4. It fetches the data from the start to the end and writes it to the other app partition. Each `Fetch` asks for up to 5 [chunks](#several-chunks) of 200 bytes, or for 2 of 1000 bytes. The bridge holds 6 blocks of 2000 bytes, from the offset on. If the data isn't there yet, the device asks again after 30 ms, and gives up with `Incomplete` after 10 seconds. Values, events and commands go first at any time.
5. After the last byte, the device compares the SHA-256. Only then does it choose the new partition. It sends `Done` and restarts.
6. The new firmware is on trial. It is kept once the bridge has answered it. If that takes more than 5 minutes, or if it restarts or sleeps before that, the bootloader starts the old one again. An ESP8266 has [no trial](design.md#esp8266-devices): it keeps the new one in any case.
7. The first packet with a new `epoch` tells the bridge the result. An unchanged `desc_hash` means that the old firmware runs.

A device that loses the connection keeps what it has as long as it stays on. It then fetches the manifest again, and if that is still the same, it goes on with the first byte that it doesn't have. Otherwise, and after a deep sleep, it starts from the beginning, as devices up to version 0.25.0 always do. After 3 tries in a row without new data, the bridge drops the update. One download runs at a time, and it lapses 10 seconds after the last `Fetch`. A reboot of the bridge drops the update.

### Several chunks

Most of the time of a download goes into waiting for the next answer, so one `Fetch` can get several `Block` packets. All have the same `in_reply_to`, and the `offset` rises by 200 from one to the next. They end early at the end of a block of 2000 bytes or of the firmware.

- If one is missing, the device keeps the ones after it, and next asks only for the missing part. Up to version 0.29.0, it takes them only in order, and asks for all of them again.
- If the next one doesn't come in time, the device asks again from the first byte that it doesn't have. It waits for 50 ms, or for 100 ms for the first one through a relay, or for 3 times as long as the slowest one took lately, up to 250 ms. With a weak signal, the radios repeat each packet many times, and the answer is only late. One that comes after the device has asked again still counts.
- If the last ones don't come, it then asks for as many as came, and at least for 1. After 4 full answers in a row, it asks for 1 more. If a `Fetch` for several gets no answer after two tries, it asks for 1. So a download also gets through where only single packets do.
- An older bridge refuses a `Fetch` with `chunks`, and has 0 as the `offset` of the manifest. The device then always asks for 1, and leaves `chunks` out. An older device does so with every bridge.
- If the device's radio doesn't confirm the last packet of an answer, the bridge sends it again, up to twice. It doesn't do this for the others, because the device asks for those.
- A relay needs nothing for this. It passes on each packet by itself.
- An ESP8266 can't take packets while it writes to its flash. So it writes only when an answer is complete, and asks for more after that. An ESP32 asks first and then writes, so the bridge can work on the next answer in that time. The time that a write takes doesn't count as waiting for an answer, on any chip.

### One path for an update {#update-path}

With relays, a packet can reach the bridge in several ways. From the moment that the user starts an update, the bridge sends all its answers to the device on one path: directly, or through one relay.

- It begins directly if it has heard the device's own radio in the last 2 minutes, and otherwise with the radio that the first packet came from.
- It ignores copies of a packet that come within 40 ms after it has answered the first one. A later one means that the answer got lost. The bridge then answers on its path again, and also on each other one that a copy of this try comes on. If yet another one comes later, the path doesn't work at the moment, so the bridge begins with the way that this one came.
- A lost answer counts 3, and a `Fetch` that asks for later data takes back 1. A `Fetch` that asks for the same data again also counts 3, or 1 if it asks for [long or fast frames](#long-and-fast), because the device can still give those up. Above 8, the path has failed.
- The bridge then takes the path with the fewest failures for its successes, which can be the same one again. If two are equal, it takes the one with the stronger signal at the bridge. It counts at most 64 successes, and a failure takes away three quarters of them. So a relay that has worked well stays after a bad moment, but not if it loses power.
- If the path is a relay that can't [pass on long frames](#relays-and-updates), and a packet comes through one that can, the bridge moves there. If that one has failed before, it does so only after 16 answers got through on the slower way, then after 32 more, and then never again.
- If only [the lowest rate](#long-and-fast) gets through on the path, the bridge once tries each other path that could be faster. That is the direct way, or a relay that passes on long frames. The path that it leaves counts as failed once.
- It takes only a path on which it has heard the device in the last 3 seconds. Up to version 0.29.0, it could go back to the direct way although the device was out of reach.
- The device needs to know nothing about this. It takes from the answers whether it needs a relay.

### Long and fast frames {#long-and-fast}

ESP-NOW sends at 1 Mbit/s, so a frame of 250 bytes is in the air for more than 2 ms. Two ways make a download faster. With the manifest, the bridge says which ones it can use, and the device asks for them in `ways`.

| Bit | Way | Who can use it |
|---|---|---|
| 0 | Chunks of 1000 bytes in ESP-NOW v2 frames, up to 2 for one `Fetch` | A bridge and a device on an ESP32 with ESP-IDF 5.4 or later. The bridge also needs `max_payload_size: 1042` or more under `espnow` |
| 1 | At up to 11 Mbit/s | Every device, also an ESP8266, because all of them receive at any rate |

- Only `Block` packets with data use them. All others stay at 250 bytes and 1 Mbit/s, which reaches farthest.
- **The bridge looks for the highest rate that gets through**: 11, 5.5 or 1 Mbit/s, all of 802.11b. It starts with the highest, and goes one down when the radio of the device doesn't confirm two frames that are fewer than 8 others apart. After 32 confirmed frames, it tries the next higher rate again, and then after twice as many each time that it fails. Versions 0.23.0 and 0.23.1 send at 12 Mbit/s, and don't look for another rate.
- **At 1 Mbit/s, the bridge sends no long frames**, except for a `Fetch` for a single one. One takes 12 ms, and most get lost if some do. The device gets the same data in chunks of 200 bytes.
- **The device goes back by itself if they don't get through.** An answer that doesn't come in full counts 3, and a full one takes back 1. Above 8, the device gives up the higher rate, and later in the same way the long frames.
- **It tries them again**, because it may only have been a bad moment. That is after 16 full answers in the slower way, and then after twice as many each time that they fail. Two losses in a row are enough then to give them up.
- Without a relay, the device sends a `Fetch` for one of these ways only to the bridge's address, but every 16th one as a broadcast. So the bridge gets to know if a relay is near, which may be a better way.
- A device that has less than 1000 bytes left in a block of 2000 asks for chunks of 200 there.
- A bridge refuses a `Fetch` with a bit that it doesn't know. An older one refuses `ways` as a whole, so a device never sends it without the offer.

### Through a relay {#relays-and-updates}

Up to version 0.26.0, all data through a relay goes in chunks of 200 bytes at 1 Mbit/s, and the relay broadcasts it. Now:

- The bridge sends `Block` packets with data to a relay at the highest rate that gets through, also if the device didn't ask for it. Between them, it doesn't matter what the device can do.
- A relay remembers from which radio the last `Fetch` of each device came. For 1 second, it sends the `Block` that answers it to that address instead of as a broadcast. The radio at that address confirms the frame, and the relay's radio repeats it if not.
- Two relays can hear the same device, and the one near the bridge may hear only some of its packets. If the relay near the bridge got the last `Fetch` only from the other one, but others from the device itself, it broadcasts the `Block`, so that the other one passes it on. It also does that for the next 4 answers if the device sends a `Fetch` again after an answer went to its own address. Each time that this happens, it's for twice as many, up to 64. Up to version 0.29.0, one packet from the device's own radio was enough for a whole second, and such an update could take many minutes.
- A `Block` answers a `Fetch` if its `peer_epoch` is the `epoch` of the `Fetch`, the other way around too, and both have the same `desc_hash`. The relay can't check if a `Fetch` is genuine. So the address of the device itself counts more than any other for the same `Fetch`, and if the `Block` fits several devices, or the `Fetch` came from several relays, the relay broadcasts it as before.
- Bit 2 in the offer with the manifest says that the bridge can use the ways through a relay too. It is never in a `Fetch`. Without it, a device asks for neither way as long as its answers come through a relay.
- If the device asks for the higher rate, the bridge writes 2 into the upper 4 bits of the last header byte of each `Block`, where a packet of a device has `tries`. The relay then also sends at 11 Mbit/s. 1 would mean 5.5 Mbit/s, and 0 is 1 Mbit/s.
- A relay that can pass on long frames says so in the [extras](#hello) of its `Hello`. An ESP8266 and older relays can't. Through those, and through two relays in a row, the bridge sends the same data in chunks of 200 bytes, even if the device asked for long ones. A `Fetch` for a single long one gets an empty `Block` there, because the device would take a gap or a copy in several short ones for a damaged firmware. Through a relay, a device therefore asks for long ones only at the start of a block of 2000 bytes.
- Through a relay, a device that has too much trouble gives up the long frames first, and then the rate. An ESP8266 and older relays ignore the rate, so there the second part of the way stays at 1 Mbit/s.
- When the answers change between directly and through a relay, the device tries both ways again.

## Pairing

Pairing gives a device and the bridge a shared key. Both make a new X25519 key pair for it. A device without a pairing code uses `PairReq` and `PairResp`. One with a code uses `CodePairReq` and `CodePairResp`, which came with version 0.21.0, and `PairReq` for older bridges.

### PairReq

The payload is the device's public key, 32 bytes. `peer_epoch` says what the device knows about codes: 0 if it is older than 0.21.0, 1 if it has no code, and 2 if it has one and sends `CodePairReq` too. Older bridges ignore it. The device broadcasts the same packet every 120 ms, each time on the next channel, for at most 60 seconds. If it can lower its [transmit power](#transmit-power), every second round of all channels goes out at low power. `tries` is 1 in those frames, and 0 at full power.

A device with a code sends `CodePairReq` on all channels in the same way, at each power, and then `PairReq`, and so on in turn.

### PairResp

| Field | Size | Value |
|---|---|---|
| `device_key` | 32 | The public key from the `PairReq`, so that the device can match it |
| `bridge_key` | 32 | The bridge's public key |
| `confirm` | 8 | Shows that the bridge has the shared secret and the pairing code |

### Key derivation

```
shared  = X25519(own private key, other public key)
message = "espnow2mqtt pair v1" | label | 0x00 | device_key | bridge_key
          | device MAC | bridge MAC | code length (u8) | code
key     = the first 16 bytes of HMAC-SHA256(shared, message) with label "key"
confirm = the first 8 bytes of HMAC-SHA256(shared, message) with label "confirm"
```

`code` is the pairing code, 0 to 32 bytes. An all-zero X25519 result fails, because it means that the other public key was not a real one.

### CodePairReq

| Field | Size | Value |
|---|---|---|
| `session` | 16 | Random bytes, new for each `device_key` |
| `device_key` | 32 | The device's public key, made with the code |

`peer_epoch` is 0.

### CodePairResp

| Field | Size | Value |
|---|---|---|
| `device_key` | 32 | The public key from the `CodePairReq`, so that the device can match it |
| `bridge_key` | 32 | The bridge's public key, made with the code |
| `confirm` | 16 | Shows that the bridge has the same code |

### Key derivation with a code

This is CPACE-X25519-SHA512 of [draft-irtf-cfrg-cpace-21](https://datatracker.ietf.org/doc/draft-irtf-cfrg-cpace/21/), with the device as the initiator. `calculate_generator`, `lv_cat` and the ISK are as the draft defines them.

| Input of the draft | Value |
|---|---|
| `PRS` | The pairing code, 1 to 32 bytes |
| `CI` | `"espnow2mqtt pair v2"`, then the device's MAC address |
| `sid` | `session` |
| `ADa` | empty |
| `ADb` | The bridge's MAC address, which is the `origin` of the `CodePairResp` |

```
g          = calculate_generator(SHA-512, PRS, CI, sid)
public key = X25519(own private key, g)
shared     = X25519(own private key, other public key)
ISK        = SHA-512(lv_cat("CPace255_ISK", sid, shared) | lv_cat(device_key, ADa) | lv_cat(bridge_key, ADb))
key        = the first 16 bytes of HMAC-SHA256(ISK, "espnow2mqtt pair v2key")
confirm    = the first 16 bytes of HMAC-SHA256(SHA-512("CPaceMac" | sid | ISK), lv_cat(bridge_key, ADb))
```

An all-zero X25519 result fails here too. The device sends no confirmation of its own, because its first `Describe` is sealed with the key.

### Which request the bridge answers

| Request | No code is set | A code is set |
|---|---|---|
| `CodePairReq` | refused with `NeedsCode` | answered |
| `PairReq` with `peer_epoch` 0 | answered | refused with `TooOldForCode` |
| `PairReq` with `peer_epoch` 1 | answered | refused with `HasNoCode` |
| `PairReq` with `peer_epoch` 2 | refused with `NeedsCode` | ignored |

The bridge sends nothing to a device that it refuses. It must not answer a `PairReq` while a code is set, whatever the request says, because `confirm` in a `PairResp` lets anybody try codes offline. Earlier versions answered if the code had 16 bytes or more, but a long code can be as easy to guess as a short one.

Each answer to a new `CodePairReq` lets the other side try one code. While **Pair new devices** is on, the bridge gives 10 of them. At the next one it refuses with `TooManyTries` and turns **Pair new devices** off. The same answer to a resent request doesn't count.

A device with a code makes new keys after each answer with a wrong `confirm`, and ends its search at the third. A device on mains power without a key then waits for 30 seconds before it looks again, and twice as long each time, up to an hour. The user's button or a restart starts over.

### Steps

1. Home Assistant sets the pairing code, if the device has one, and turns **Pair new devices** on. It turns itself off after 120 seconds.
2. The bridge accepts a `PairReq` or a `CodePairReq` only while **Pair new devices** is on, only from near devices, and only for up to 64 of them. Near means -60 dBm or stronger, or -75 dBm if `tries` says that the frame was sent at low power. A near device sounds weaker on the channels next to the bridge's, so the bridge shows `TooFarAway` only after 4 seconds without a stronger `PairReq` from it. It refuses the MAC address of a device that it has with `AlreadyPaired`, unless that device belongs to another bridge now, or has sent nothing but `Describe` since its pairing in this boot. If a `PairReq` this strong has another `version`, the bridge shows `BadVersion` as the reason and sends no answer. The first four bytes of a frame have the same meaning in every version.
3. The bridge derives the key and keeps it as a candidate. It answers a resent request with the same answer. For 5 seconds, no other device can replace the candidate.
4. The device checks `device_key` and `confirm`. It then sends `Describe` packets with the new key and `peer_epoch` 0.
5. The bridge answers `resync`, because it can't know yet if the device is there now.
6. The first `Describe` with the right `peer_epoch` proves the new key. The bridge saves it, forgets the old key and the commands of that MAC address, and turns **Pair new devices** off.
7. The device saves the new key when the bridge first uses a packet with it.

Until step 6 and step 7, both sides keep and use the old key. A failed pairing changes nothing.

#### Forget device

The bridge deletes the device's record, but keeps its key in RAM until the next reboot. It answers any packet that opens with that key with an `Ack` that has `forgotten` set, and uses nothing from the packet. The device acts on it only when `in_reply_to` is the packet it waits for. It then deletes its key, its bridge and its queued events. A device that stays awake looks for a bridge again right away. On a battery, it waits for a reset. Pairing still needs **Pair new devices**.

A device that listens hears this at once, because the bridge nudges it. If the bridge reboots before the device sends a packet, the device keeps its old key, and pairing it again needs its button.

## Device memory

| Memory | Content | When |
|---|---|---|
| Flash | `epoch` | Committed at every boot, before the first packet is sealed |
| Flash | Key, bridge MAC | Committed when pairing succeeds. The MAC also when a bridge with the same key answers from another one, after a [restore](#backup-message) |
| Flash | Id of the last batch | Committed before its commands are applied |
| Flash | Wi-Fi channel | When the bridge answered on another one |
| RTC memory | `counter`, bridge epoch, search backoff, wins of low power, sleeps with late values, number and time of the wakes, the reason for the start if no bridge has heard it, a hash of each of the last 3 lines of the log that the bridge has, and a copy of the above | Written before deep sleep, cleared on wake |

If a commit fails, the device must not send or apply anything. It restarts.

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
| `homeassistant/device/espnow2mqtt_<mac>/config` | bridge to Home Assistant | yes | [Discovery payload](#discovery-payload). Empty after **Forget device** |
| `homeassistant/device/espnow2mqtt_bridge_<mac>/config` | bridge to Home Assistant | yes | [Bridge discovery message](#bridge-discovery-message) |
| `espnow2mqtt/<mac>/state/<key>` | bridge to Home Assistant | when the entity has no `expire_after` | [State message](#state-and-event-messages) |
| `espnow2mqtt/<mac>/event/<key>` | bridge to Home Assistant | no | [Event message](#state-and-event-messages) |
| `espnow2mqtt/<mac>/call` | bridge to Home Assistant | no | [Call message](#call-message) |
| `espnow2mqtt/<mac>/picture/<key>` | bridge to Home Assistant's integration | no | A piece of a [picture](#pictures) |
| `espnow2mqtt/<mac>/image/<key>` | Home Assistant's integration to Home Assistant | no | A whole [picture](#pictures) |
| `espnow2mqtt/<mac>/reachable` | bridge to Home Assistant, and to itself after a restart | yes | [Whether the device is there](#reachable-devices). Empty after **Forget device** |
| `espnow2mqtt/<mac>/diagnostics` | bridge to Home Assistant | no | [Diagnostics message](#diagnostics-message) |
| `espnow2mqtt/<mac>/log` | bridge to Home Assistant's integration | no | [Log message](#log-message) |
| `espnow2mqtt/<mac>/watch` | bridge to Home Assistant | yes | [Watched states](#watched-states) |
| `espnow2mqtt/<mac>/actions` | bridge to Home Assistant's integration | yes | The [actions](#values-of-an-action) of the device, if it has any |
| `espnow2mqtt/<mac>/radio` | bridge to Home Assistant's integration | yes | The [radios](#radios) of the device, if it has any |
| `espnow2mqtt/<mac>/place` | bridge to Home Assistant's integration | no | [Place message](#place-message), while somebody looks for a good place |
| `espnow2mqtt/<mac>/may_read` | Home Assistant's integration to bridge | yes | [Who may read a state](#who-may-read-a-state). Empty after **Forget device** |
| `espnow2mqtt/<mac>/set/<key>` | Home Assistant to bridge | no | [Command](#commands) |
| `espnow2mqtt/<mac>/update` | bridge to Home Assistant | yes | [Update message](#update-message), if the device takes updates |
| `espnow2mqtt/<mac>/download` | bridge to Home Assistant's integration | no | [Download message](#download-message), after a download |
| `espnow2mqtt/firmware/<product>` | `tools/ota.py` to bridge | yes | [Manifest](#manifest) |
| `espnow2mqtt/firmware/<product>/<build>/<index>` | `tools/ota.py` to bridge | yes | Bytes `index` × 2000 and up of the firmware, 2000 bytes or the rest |
| `espnow2mqtt/<name>/availability` | bridge to Home Assistant | yes | `online` or `offline` |
| `espnow2mqtt/<name>/state` | bridge to Home Assistant | yes | [Bridge state message](#bridge-state-message) |
| `espnow2mqtt/<name>/backup` | bridge to itself | yes | [Backup message](#backup-message) |
| `espnow2mqtt/<name>/backup_old` | bridge | yes | The last backup that a new bridge couldn't read and replaced |
| `espnow2mqtt/<name>/set/permit_join` | Home Assistant to bridge | no | `ON` or `OFF` |
| `espnow2mqtt/<name>/set/pairing_code` | Home Assistant to bridge | no | The pairing code, at most 32 bytes |
| `espnow2mqtt/<name>/set/led` | Home Assistant to bridge | no | `ON` or `OFF`, only if the bridge has an LED to switch |
| `espnow2mqtt/<name>/set/long_range` | Home Assistant to bridge | no | `ON` or `OFF`, for [Long Range mode](#long-range-mode). Only if the bridge's chip has it. The bridge restarts after a change |
| `espnow2mqtt/<name>/set/time` | Home Assistant to bridge | no | The time in seconds since 1970, in UTC, for devices that ask for `bridge.time`. For a bridge with `links_version` 5, more words can follow: the seconds to add for the time in Home Assistant's time zone, and if that changes soon, when it does and the seconds from then on, such as `1774700000 3600 1774746000 7200` |
| `espnow2mqtt/<name>/health` | bridge to Home Assistant | yes | [Health message](#health-message) |
| `espnow2mqtt/<name>/links` | Home Assistant to bridge, and back if the broker lost it | yes | [Links](#links) |
| `espnow2mqtt/<name>/connections` | Home Assistant to bridge | yes | [Connections](#connections) that somebody chose |
| `espnow2mqtt/<name>/set/try_link` | Home Assistant to bridge | no | A line of the links, which the bridge [runs now](#result-of-a-link) |
| `espnow2mqtt/<name>/link_result` | bridge to Home Assistant | no | [What a link did](#result-of-a-link) |
| `espnow2mqtt/<name>/claim` | bridge to bridges | no | [Claim](#bridge-names) |
| `espnow2mqtt/<name>/move` | another bridge to this one | no | [A device that moves](#move-to-another-bridge) |
| `espnow2mqtt/<name>/move_result` | bridge to Home Assistant's integration | no | [What came of a move](#move-to-another-bridge) |
| `espnow2mqtt/<mac>/owner` | bridge to bridges | yes | [Owner](#owner-of-a-device), also for Home Assistant's integration, which ends all permissions when the key changes. Empty after **Forget device** |
| `statestream/<domain>/<object>/state` | Home Assistant to bridge | yes | The state of an entity, from `mqtt_statestream` |
| `statestream/<domain>/<object>/<attribute>` | Home Assistant to bridge | yes | An attribute as JSON, from `mqtt_statestream` |

All messages of the bridge use QoS 0, because an MQTT client may send a message with QoS 1 twice, and the second copy can arrive after a newer message.

After every connect, the bridge publishes discovery and its own state again. It also publishes again the values that it published in the last 45 seconds before the connection ended, at most 64, each after the discovery of its device. A value that can expire is left out if it is older than 30 seconds. Events and calls are never published again.

The bridge subscribes to `espnow2mqtt/<mac>/set/+` for each of its devices, and otherwise to exact topics only. Before that, it clears a retained message on each command topic of the device, because a retained command would run again at every connect. On a USB cable, Home Assistant allows no other wildcard, and its `Connected` message says that it takes this one. With an older version of the integration, which refuses it, the bridge subscribes to each command topic by itself.

### Bridge names

`<name>` is `bridge` by default. It has 1 to 32 of the characters `a-z`, `0-9` and `_`. It can't be `firmware` or 12 hex digits, because those have topics on the same level.

After every connect, a bridge subscribes to the owner topics and the [reachable](#reachable-devices) topics of its devices, and then to its claim topic. It publishes `<mac> ask` there, with its own MAC address, and again every 500 ms until it hears its own claim, for at most 3 seconds. The broker sends the retained owners first, so the bridge knows them when the claim comes back. Until then it treats every frame as it does without MQTT.

A bridge that hears the claim of another one with its name either answers `<mac> answer` or gives up the name:

| This bridge | Hears `ask` | Hears `answer` |
|---|---|---|
| has had the name for 3 seconds | answers | gives up if its MAC address is the higher one, otherwise answers |
| connected a moment ago | gives up if its MAC address is the higher one, otherwise answers | gives up |

A bridge that gives up takes the name `bridge_` plus the last 6 digits of its MAC address, saves it and restarts without the shutdown message. If its name comes from the YAML, it keeps the name, leaves the pairing topics, the state and the backup to the other one, and logs that.

A bridge publishes its state and its backup, looks for a backup, and takes over new [links](#links), only 3 seconds after its claim came back. If its availability topic says `offline` while it is connected, it publishes `online` again.

### Owner of a device

`<bridge mac> <epoch> <mark>`, such as `3485180d0e0f 12 9f86d081884c7d65`. The epoch is the bridge's when it published the message. The mark is the first 8 bytes of HMAC-SHA256(device key, `espnow2mqtt owner v1`) in hex.

A bridge publishes it with the first packet that it accepts from a device after a connect, unless the topic already has its own. When it sees the message of another bridge for one of its devices:

- **Another mark:** the device was paired there. The bridge stops announcing it and unsubscribes from its commands, but keeps the key. If a packet arrives that this key opens, the bridge publishes itself as the owner and announces the device again. It also announces the device again when its own message arrives after the other one. That happens right after a pairing, because the broker first sends the owner that it had. If the message goes away, the other bridge forgot the device, and this one erases its key.
- **The same mark and a higher epoch than its own** (or the same epoch and a lower MAC address): the other bridge has restored a backup, or the device [moved](#move-to-another-bridge) there. This one deletes the key.
- **The same mark otherwise:** this bridge publishes itself as the owner.

A bridge that becomes the owner while the topic has no message, or another bridge's, sends the discovery message again, because another bridge could have sent one.

A bridge that loses a device after it announced it publishes `announce` on the owner topic, not retained. The owner then sends the discovery message again, because the two may have crossed.

### Move to another bridge

A device moves without a new pairing when its bridge gives its key to another one that has the same backup key. The integration publishes the name of the new bridge to `espnow2mqtt/<mac>/set/e2m_move`. The two bridges then talk on each other's `move` topic. `<from>` is the name of the bridge that sends the message. None of the messages is retained.

| Sent by | Message | Meaning |
|---|---|---|
| Old bridge | `ask <from> <mac>` | Can you take this device? Every second, for at most 5 seconds |
| New bridge | `ready <from> <mac> <text>` | Yes, with its challenge and its epochs |
| New bridge | `refused <from> <mac> <error>` | No, with the name of the error, such as `TooManyDevices`, `Busy` while it waits for the device of another bridge or gives one away itself, or `UnreadableBackup` while there is a backup under its name that it can't open |
| Old bridge | `give <from> <text>` | The device. Every second, for at most 6 seconds |

The texts of `ready` and `give` are encrypted like a [backup](#backup-message), with `e2m-ready-1:` and `e2m-move-1:` as the prefixes.

1. The new bridge makes a challenge of 8 random bytes. It counts once, and only for 15 seconds, however often the old bridge asks. The plaintext of `ready` is the challenge, the device's MAC address (6), the `epoch` that the new bridge uses now (`u32`), and the highest one that it has reserved or knows from an earlier move (`u32`).
2. Only the first `ready` counts. The old bridge chooses the `epoch` with which the new one has to begin, as described below. It saves this epoch and publishes its own backup with it before it gives the key away.
3. The old bridge sends the device a [`Nudge`](#nudge) and is silent for it from then on, for at most 9 seconds: it sends the device nothing and accepts nothing from it. It waits until 3 seconds have passed since the last packet that it accepted, so that the new bridge can't accept the same one again.
4. The plaintext of `give` is the challenge (8 bytes), the `epoch` for the new bridge (`u32`), the device's MAC address (6) and key (16), a byte with bit 0 set if the device is always on, the length of the settings that wait for it (`u16`), these settings, and its description if the bridge has one.
5. The new bridge checks the challenge and the MAC address. If the epoch in the message is higher than its own, it goes on with that one for all of its devices. It refuses one that isn't at least 524288 above all that it has reserved or knows, with `BadValue`. It saves the epoch, then the device, and then publishes itself as the [owner](#owner-of-a-device) and announces the device.
6. The old bridge sees the same mark with the epoch that it chose, or a higher one, deletes the key and publishes `<mac> <new bridge> moved` to `espnow2mqtt/<name>/move_result`. If the move doesn't work, it publishes the name of the error in place of `moved`, such as `NoAnswer`, `NoBackupKey` or `AuthFailed`.

**The epoch.** If the old bridge hears no owner in time, it serves the device again, while the new one may have the key too. The user may then move the device to a third bridge. So each bridge that gets the key begins far above all that may have had it before. The old bridge knows the highest `epoch` of those: the higher one of what it has reserved and what it saved in an earlier move that got no answer. If the new bridge already uses an epoch that is at least 1048576 higher, it keeps that one. Otherwise, it gets the highest `epoch` that either of the two knows, plus 1048576, plus a random number of 20 bits. When the old bridge hears that the move worked, it saves the value from before this move again, because it has deleted its own copy of the key.

A bridge gives no device away while it waits for one, because its epochs would then be other than it said in `ready`.

A bridge from an earlier move without an answer can come back during the next move. Its epoch is lower than the one that the old bridge has just chosen. The old bridge then deletes the key too, but it reports `UnknownDevice` and keeps the saved epoch.

The message of the new owner can still come later. The one with the highest epoch keeps the device, and that is the one of the last move.

The device notices that its bridge doesn't answer and [searches](#finding-the-bridge) for it. Half of its tries are broadcasts, and the new bridge answers one with the device's key, as after a restore. So this works with every device that can follow a restored backup.

**Back again.** The old bridge keeps the key of up to 16 devices that moved in its RAM. If it hears new packets of such a device over at least 6 seconds that still name an old `peer_epoch`, the device has not found the new bridge. The old one then publishes `<its own name> if_silent` to `espnow2mqtt/<mac>/set/e2m_move`, at most three times. The new bridge gives the device back in the same way, but only if it has never heard it.

### Commands

| Kind | Accepted text | Value in the `Set` |
|---|---|---|
| `Number` | A finite number within the entity's range | `F32` |
| `Switch` | `ON` or `OFF` | `Bool` |
| `Select` | One of the options | `Enum` |
| `Button` | `PRESS` | `Bool`, always 1 |
| `Text` | Any text of at most 63 bytes | `Str` |
| `Date` | A date such as `2026-12-25` | `Str` |
| `Time` | A time such as `07:30:00` or `07:30`. Parts of a second are dropped | `Str` |
| `DateTime` | Both, with a time zone, such as `2026-12-25T08:30:00+01:00`. The bridge changes it to UTC | `Str` |
| `InfraredEmitter` | The frequency in Hz and the times in microseconds, with commas between them, such as `38000,9000,-4500,560`. The light is off for a negative time. Times in a row with the same sign are added up, and what comes before the first light is left out | One `Part` or several |
| `RadioTransmitter` | `OOK`, the frequency in Hz, how many times to send it, from 1 to 255, and the times in microseconds, with commas between them, such as `OOK,433920000,10,350,-10850,1050,-350`. The rest is as for an `InfraredEmitter` | One `Part` or several |
| `AlarmPanel` | `DISARM`, or `ARM_HOME`, `ARM_AWAY`, `ARM_NIGHT`, `ARM_VACATION`, `ARM_CUSTOM_BYPASS` or `TRIGGER` if its options have it. After a space, the code that somebody typed, if any. At most 63 bytes in all | `Str`, the same text. The device checks the code |
| `Notify` | Any text that isn't empty | One `Part` or several |
| `Action` | A JSON object with the [values](#values-of-an-action) that the entity names, of up to 1980 bytes | One `Part` or several |
| `Light`, `Cover`, `Valve`, `Lock`, `Fan`, `Climate`, `Siren`, `Humidifier`, `WaterHeater`, `Vacuum`, `LawnMower` | See [below](#commands-with-attributes) | `Attributes` |

The bridge refuses any other text with `BadValue`. It logs that and queues nothing.

#### Commands with attributes

Such a command is a list of words and of `name=value` pairs with commas between them, such as `ON,brightness=128,transition=1.5`. The names are those of the [attributes](#attributes), and only those that the description lists are accepted, and `flash` for a light with its hint. One message is one command, so a light gets its color and its brightness together.

| Kind | Words |
|---|---|
| `Light`, `Fan`, `Siren`, `Humidifier` | `ON`, `OFF` |
| `WaterHeater` | `ON` and `OFF` if it lists `On` |
| `Cover`, `Valve` | `OPEN`, `CLOSE`, and `STOP` if it lists `Motion` |
| `Lock` | `LOCK`, `UNLOCK`, and `OPEN` if it lists `Latch` |
| `Vacuum`, `LawnMower` | `START`, `PAUSE`, `STOP`, `DOCK`, `CLEAN_SPOT` and `LOCATE`, if the options of its `Task` have it |

- A color is six hex digits, such as `color=ff8001`. `oscillating` is `ON` or `OFF`. `direction` is `forward` or `reverse`. `preset=none` means no preset.
- An effect, a mode, a preset or a tone takes the rest of the text, because its name can have a comma. So it comes last.
- A command for a `Vacuum` or a `LawnMower` has only one word. For a `Vacuum`, it can also be one of its fan speeds, just as it is, because Home Assistant has no template for it.
- A speed or a preset turns a fan on. `speed=0` turns it off.

A new command for the same entity adds to the one that waits, and wins where both set the same attribute. Some contradict each other:

- Turning off removes everything that waited before.
- A `Flash` stays alone, because the light forgets everything that comes with it. If another command waits already, the flash is dropped, and a later command removes a flash that waits.
- `STOP` removes a position and a tilt, and the other way round.
- A color removes a color temperature, a speed removes a preset, and the other way round.
- `ON` for a water heater removes a mode, and the other way round.
- A lock does only the newest command, and a robot only the newest task.

### Presence

The bridge publishes `home` or `not_home`, retained, on the state topic of a `Presence`, whenever that changes.

- **Home:** the bridge accepted a packet of the device, directly or through a relay, whose `desc_hash` is that of the stored description. A `Describe` counts only right after a pairing. The bridge first makes sure that the packet is a new one, with a [resync](#ack) if it has to.
- **Away:** the bridge has accepted none for the time in the description. After a start or a connect to MQTT, the bridge counts from then on, and it says nothing while MQTT is disconnected.

A device without anything to report sends a `Hello` after each wake. A listening device sends one at least three times in the time after which it would be away.

### Links

A link lets an event or a sensor of one device set a control of another one. The bridge does that by itself. It keeps the links of the last message in flash. The message is text, with `e2m-links-1` in the first line and one link in each other line:

```
e2m-links-1
246f28a1b2c3 9f86d081884c7d65 button 246f28ffffff light TOGGLE single
246f28a1b2c4 1b4f0e9851971998 motion 246f28ffffff light ON+300 on
246f28a1b2c4 1b4f0e9851971998 humidity 246f28eeeeee fan ON+0 above 60 57
246f28a1b2c4 1b4f0e9851971998 motion 246f28ffffff spot ON+300 on | if 246f28a1b2c5 lux below 40
```

| Word | Value |
|---|---|
| 1 | MAC address of the device that starts it |
| 2 | The mark of its key, as in the [owner message](#owner-of-a-device). With another key, the device starts nothing |
| 3 | Key of the `Event`, the `BinarySensor` or the `Sensor` that starts it |
| 4 | MAC address of the device to control |
| 5 | Key of the entity to control |
| 6 | A [command](#commands) without spaces, or `TOGGLE`, `BRIGHTER`, `DARKER` or `NEXT`. After `ON`, `OFF`, `OPEN`, `CLOSE` and `TOGGLE`, also with more behind a comma, `+` and a number of seconds up to 86400 say that the bridge [sets it back](#end-of-a-link) |
| Rest of the line | What starts it, see below. It can have spaces. At the end, ` \| if ` and [a condition](#condition-of-a-link) can follow |

| Entity | What starts it |
|---|---|
| `Event` | The event type |
| `BinarySensor` | `on` or `off`, when it changes to that |
| `Sensor` | `above`, a limit and a second one that is not higher. It starts when the value goes above the first, and again only after the value was below the second |
| `Sensor` | `below`, a limit and a second one that is not lower. The same the other way round |

- The first value of a sensor after a start of the bridge, after a new description or after an unknown value is no change. It starts only a link with an end.
- The bridge skips a line that it can't read, a line that is there twice, and everything after 64 links. It ignores a message with another first line.
- The first line alone removes all links, and so does an empty message while the bridge is connected. If the broker has no message 3 seconds after a connect, the bridge publishes the links that it has.
- Only a `Light`, a `Switch`, a `Fan`, a `Siren`, a `Humidifier` and a `Cover` can be controlled, but no `Cover` with the `device_class` `door`, `garage` or `gate`, and nothing with the `entity_category` `config`.
- The bridge follows the links of an event when it uses the report, after all [checks](#frame-checks), so once per event at most. The event also goes to Home Assistant.
- The command goes the same way as one from MQTT. It expires after 60 seconds, or earlier if other commands for the entity do.
- `TOGGLE` is for a `Light`, a `Switch`, a `Fan`, a `Siren` and a `Humidifier`. It turns off what is on, by the last report or the last command since the bridge started. Otherwise it turns on. A command that expired before the device had it doesn't count, also for `NEXT` and the two below.
- `BRIGHTER` and `DARKER` are for a `Light` with `Brightness`. The bridge sends `ON,brightness=` with the next multiple of 51 above or below what it knows, from 13 to 255. If the light is off, `BRIGHTER` turns it on with 51, and `DARKER` does nothing. If the bridge knows no brightness, it starts from 128.
- `NEXT` is for a `Cover`. It sends `STOP` to one that moves, by its last report. Otherwise it sends `CLOSE` to one that is open or that opened last, and `OPEN` to any other. A cover that stopped on its way goes back to where it came from. A cover that never reports `Motion` opens and closes in turn. After a start, the bridge takes `open`, `opening`, `closed` and `closing` from the state of the cover at the broker, until the cover reports.
- Both devices must belong to this bridge.
- A `Report` with a value that passes a limit of a link must be as recent as one with an event, see [freshness](#freshness).
- A bridge with `links_version` 5 in its [health message](#health-message) does all of this. One with 4 never starts a link with a [condition](#condition-of-a-link). One with 3 also doesn't say [what a link did](#result-of-a-link), and can't run one for Home Assistant. One with 2 also knows no `NEXT` and no `TOGGLE` with a `+`. An older one knows only events, no `BRIGHTER` and `DARKER` and nothing with a `+`. A bridge does nothing for a line that it doesn't know.

#### Condition of a link

With ` | if ` and one of these at the end of its line, a link starts only if that is true at that moment:

| Condition | True if |
|---|---|
| `246f28a1b2c5 lux below 40` | The last value of this `Sensor` is below the limit. `above` is the other way round |
| `246f28ffffff light on` | This `Light`, `Switch`, `Fan`, `Siren`, `Humidifier` or `BinarySensor` is on. `off` is the other way round |
| `time 22:00 06:00` | It is 22:00 or later, or before 06:00. If the first time is the earlier one, both have to hold. The two differ |

- The bridge looks at the last report of the device, and for a control also at the last command. After a start, it reads the state from the broker, if that has one.
- The condition is true if nobody knows: without a value since the start, after an unknown value, if the device is silent for as long as it takes to be [gone](#reachable-devices), and without the time.
- The time of the day is that of Home Assistant, which comes with the [time](#topics).
- If the device is not paired with this bridge, or has no such entity, the link does nothing.
- The bridge looks before it runs any link of a report. So of two links for the same event, one for a light that is on and one for the same light if it is off, one runs.
- A link with `+` doesn't look again while it is [open](#end-of-a-link), or while another one with the same condition is open that sets the same control back to the same.
- A `Report` that changes whether a condition is true must be as recent as one with an event, see [freshness](#freshness).
- Anything else behind ` | if ` is a part of what starts the link. No event has that name, so a bridge does nothing for a condition that it doesn't know. An older bridge reads all of them like that.

#### End of a link

A link with `+` in its command is open from when it has set the control until it sets it back. The seconds start when what started it is over:

- for an event, at once
- for a sensor, when it says that its condition no longer holds, or that its value is unknown
- when the bridge has heard nothing from the device of the sensor for as long as it takes to be [gone](#reachable-devices), or when that device is no longer paired or has a new description

If the link starts again before they are over, they start again at the next end. Then the bridge sends `OFF` after `ON`, `ON` after `OFF`, `CLOSE` after `OPEN` and `OPEN` after `CLOSE`.

A `TOGGLE` with `+` that turns the control on sends `OFF` after the seconds. One that turns it off ends the link, and nothing sets it back. So a press turns a light on for some time, and a press in that time turns it off at once.

- A link does not open if the control was as it wants it already, except because of another open link.
- A command from MQTT or from another link for the control closes the link, and nothing sets it back. A link that sets it back to the same is an exception: the last one that ends does it.
- If such a command wants what an open link does in the end, such as `OFF` in the time of an `ON+300`, it takes the place of that end. It waits as long as the end would for a device that is out of reach, and the link stays open until the device has it.
- The bridge keeps the open links in flash. After a start, the seconds of an event start again, and a sensor has to say that it is over.

#### Result of a link

Each time a link has something to do, the bridge says what came of it on `espnow2mqtt/<name>/link_result`: a word, a space and the line of the link as it is in the list. Home Assistant can't see otherwise what the bridge does by itself.

```text
ran 246f28a1b2c3 9f86d081884c7d65 button 246f28ffffff light TOGGLE single
```

| Word | What happened |
|---|---|
| `ran` | The bridge has the command for the device, which listens |
| `waits` | The same, but the device sleeps or has been silent for as long as it takes to be [gone](#reachable-devices). It gets the command only if it asks before the command expires |
| `back` | The bridge has the command that sets the control back, at the [end of the link](#end-of-a-link) |
| `unmet` | The [condition](#condition-of-a-link) was not true |
| `unchecked` | The bridge doesn't have what the condition looks at |
| `nothing` | There was nothing to do, such as `DARKER` for a light that is off |
| `UnknownDevice`, `UnknownEntity`, `Unsupported`, `BadValue`, `QueueFull` | Why the bridge could not do it: the device is not paired with it, the device has no such entity, a link may not control the entity, the command doesn't fit the entity, or too much waits for the device |
| `unknown` | The answer to a line on `set/try_link` that is not in the list. The rest is that line as it came |

The message is not retained, and the bridge sends none while MQTT is disconnected or before it [has its name](#bridge-names). Any other word is the name of an error, so a word that a reader doesn't know means that the link did nothing.

A line on `espnow2mqtt/<name>/set/try_link` makes the bridge run that link as if its event had come or its sensor had passed its limit. So the user sees what a link does without a walk to the button. The link must be in the list, with the same key mark and command. All rules of a link hold: its condition has to be true, a control that is as wanted already stays so, and a link with `+` sets it back after its seconds. They start at once, unless the last value of the sensor says that its condition holds. Then they start when the sensor says that it is over.

#### Without MQTT

While MQTT is disconnected, the bridge uses a `Hello` from every device that it knows, if the `desc_hash` is that of the stored description. From a device that is in a link, it also uses these packets:

- `Report` with an event that starts a link
- `Report` in which every item is a value, if one of them is of a sensor that can start a link, or of an entity in a condition
- `Report` in which every item is a value that never expires

The bridge publishes the newest values after the next connect, for at most 64 entities.

It answers any other `Hello`, any `Describe`, and a `Report` that has only values with `resync`. The device keeps what is in them, gives up at the sixth such answer, and tries again later. Without an answer, it would search all channels and lose the events of that time.

Everything else gets no answer, because the device drops it when it gives up. This way, it tries for as long as it can. A copy of a packet that the bridge has used before gets no answer either, because its message may be stuck.

An event that arrives then is not published later, and neither is a value that expires and came with it more than 30 seconds before the connect.

### Connections

How devices should reach the bridge, if somebody doesn't leave that to them. The payload has a word for each such device, with a space in between:

```text
246f28a1b2c3=246f28a1b2c4 246f28a1b2c5=direct
```

Before the `=` is the MAC address of the device. After it is that of a relay with the same bridge, or `direct` for the bridge's own radio. With two relays in a row, it is the one that the bridge hears. The bridge skips a word that it can't read, and everything after 64 devices. A new message replaces the one before it, and an empty one removes all choices. So does a broker that has none 3 seconds after a connect, because the empty one can come while the bridge is away. Home Assistant sends the list again after each of its own reconnects, for a broker that loses its retained messages.

A device takes the way on which its answers come, so it needs to know nothing about this. The bridge uses each packet at once, whichever copy comes first. But it answers only the copy from the chosen radio, and sends nudges there.

- With `tries` of 2 or more, the chosen way didn't work for this packet. The bridge then answers every copy. So the device needs about 0.1 seconds longer, and no packet gets lost.
- Each such packet adds 2 to the *trouble* of the device, and each one that is answered on the chosen way at once takes 1 away. At 4, the bridge lets the device use any way for 10 minutes. After that, the trouble is 2, so one more bad packet is enough for a pause of 20 minutes, then 40 and then 60. When the trouble is back at 0, the next pause has 10 minutes again.
- In a pause, the [diagnostics](#diagnostics-message) of the device have `"choice_failed":true`.
- A relay that isn't paired with the bridge is no choice.
- During an [update](#update-path), the bridge ignores the choice.

### Reachable devices

The payload of `espnow2mqtt/<mac>/reachable` is one of these:

| Payload | Meaning |
|---|---|
| `online` | The device sleeps, or the bridge doesn't know yet |
| `awake` | Its last `Hello` had `listening`, so it is always on |
| `offline` | The device is gone |

The bridge publishes it, always retained, before the first discovery message of the device, and then when it changes. It publishes `offline` when it has heard nothing from the device for 5 minutes if that is `awake`, and otherwise for `expire_after_s`, or never if that is 0. The time starts again at every connect to the broker. The next packet of the device ends it, and the new payload goes out before the values of that packet.

After a connect, the bridge reads what the broker retained. A device that was `awake` still counts as always on, and one that was `offline` stays so until the bridge hears it. The bridge unsubscribes from these topics when it has its name.

### Discovery payload

The discovery payload uses Home Assistant's device-based discovery, available from Home Assistant 2024.11. It uses full key names, not abbreviations. Strings are JSON-escaped as RFC 8259 requires.

| Key | Value |
|---|---|
| `device` | `identifiers` (a list with the device id), `name`, `model`, `sw_version`, and `via_device` (the bridge id). Also `suggested_area`, if the description has an [area](#description-extras). Home Assistant uses it for a device that it sees for the first time |
| `origin` | `name` is `espnow2mqtt`, `sw_version` is the library version |
| `availability` | A list with the topics `espnow2mqtt/<name>/availability` and `espnow2mqtt/<mac>/reachable`. The second has a `value_template` that makes everything but `offline` to `online` |
| `availability_mode` | `all` |
| `components` | One component per entity, keyed by the entity's `key` |

Each entity kind maps to one platform.

| Kind | `platform` | `state_topic` | `command_topic` | Kind-specific keys | `expire_after` |
|---|---|---|---|---|---|
| `Sensor` | `sensor` | state topic | no | | yes |
| `BinarySensor` | `binary_sensor` | state topic | no | | yes |
| `Event` | `event` | event topic of the entity | no | `event_types` from `options` | no |
| `TextSensor` | `sensor` | state topic | no | | yes |
| `Tag` | `tag` | none. `topic` is the event topic | no | `value_template` | no |
| `Number` | `number` | state topic | yes | `min`, `max`, `step` from `range` | no |
| `Switch` | `switch` | state topic | yes | | no |
| `Select` | `select` | state topic | yes | `options` from `options` | no |
| `Button` | `button` | none | yes | | no |
| `InfraredEmitter` | `infrared` | none | yes | `schema` is `emitter`, and `command_template` | no |
| `InfraredReceiver` | `infrared` | event topic of the entity | no | `schema` is `receiver` | no |
| `RadioTransmitter`, `RadioReceiver` | none: they are no components, but have a [message of their own](#radios) | | | | |
| `Text` | `text` | state topic | yes | `min`, `max` from `range`, or 0 and 63 | no |
| `Light` | `light` | state topic | yes | `schema` is `template` | no |
| `Cover`, `Valve`, `Lock`, `Fan` | `cover`, `valve`, `lock`, `fan` | state topic | yes | One topic key and one template key per attribute | no |
| `Siren` | `siren` | state topic | yes | `available_tones`, `support_volume_set`, `support_duration`, and the templates | no |
| `Humidifier` | `humidifier` | state topic | yes | `min_humidity`, `max_humidity`, `modes`, and one topic key and one template key per attribute | no |
| `Date`, `Time`, `DateTime` | `date`, `time`, `datetime` | state topic | yes | | no |
| `Vacuum` | `vacuum` | state topic | yes | `supported_features`, one payload key per task, and `set_fan_speed_topic` and `fan_speed_list` | no |
| `LawnMower` | `lawn_mower` | none. `activity_state_topic` is the state topic | none. Each task has its own key for it | `activity_value_template`, and one topic key and one template key per task | no |
| `Picture` | `image` | none. `image_topic` is the image topic | no | `content_type` is `image/jpeg` | no |
| `AlarmPanel` | `alarm_control_panel` | state topic | yes | `supported_features`, `code`, `code_arm_required`, `code_trigger_required`, `command_template` | no |
| `Notify` | `notify` | none | yes | | no |
| `Action` | none: it is no component, and the bridge only listens on its command topic | | | | |
| `Presence` | `device_tracker` | state topic | no | `source_type` is `router`, and its own `availability` | no |
| `Climate` | `climate` | none, because each attribute has its own key | none, for the same reason | The same, and `modes`, `min_temp`, `max_temp`, `temp_step`, `temperature_unit` | no |
| `WaterHeater` | `water_heater` | none, for the same reason | none, for the same reason | The same, and `modes`, `min_temp`, `max_temp`, `temperature_unit` | no |

The `code` of an `AlarmPanel` is `REMOTE_CODE` or `REMOTE_CODE_TEXT`, so Home Assistant asks for a code and passes it on. A `Presence` has only its own state topic in its `availability`, and any message there makes it available. So it keeps its state while the bridge is off, and nobody seems to leave.

An entity with attributes has one state topic and one command topic, although Home Assistant could use one for each attribute. All of its topic keys name these two, and the templates pick the value out or write the command.

Every component has these keys, in this order, when they apply.

| Key | Value | Present |
|---|---|---|
| `platform` | From the kind table | Always |
| `name` | Entity `name`, or `null` if it is empty or the name of the device | Always |
| `unique_id` | `espnow2mqtt_<mac>_<key>` | Always |
| `state_topic` | From the kind table | When the kind table names one |
| `event_types` | Entity `options` | `Event` |
| `availability` | Only the topic of the bridge, or the state topic of a `Presence` | `Event` and `Presence` |
| `command_topic` | `espnow2mqtt/<mac>/set/<key>` | When the kind table says yes |
| `options` | Entity `options` | `Select` |
| `min`, `max`, `step` | Entity `range`, with a `step` of at least 0.001 | `Number` |
| `unit_of_measurement` | Entity `unit` | When present |
| `device_class` | Entity `device_class` | When present. A `Sensor` with a `unit` that Home Assistant doesn't take for this class goes without it |
| `state_class` | Entity `state_class` | When present |
| `entity_category` | Entity `entity_category` | When present |
| `icon` | Entity `icon` | When present |
| `suggested_display_precision` | The digit in the `options` | `Sensor`, when present |
| `enabled_by_default` | `false` for hint 1 | When present |
| `mode` | `password`, `box` or `slider` for the hints 0, 2 and 3 | `Text` and `Number`, when present |
| `optimistic` | `true` for hint 4 | `Switch`, when present |
| `expire_after` | `expire_after_s` | When the kind table says yes and `expire_after_s` is above 0 |

- Only the `sensor` and `binary_sensor` platforms accept `expire_after`.
- All other optional entity fields pass through unchanged. Home Assistant drops keys that a platform does not support.

### Radios

Home Assistant's MQTT integration has no radios, and it refuses a device with a component that it doesn't know. So the bridge publishes the `RadioTransmitter` and `RadioReceiver` entities of a device to `espnow2mqtt/<mac>/radio`, and Home Assistant's integration makes an entity of each, on the device that MQTT has made. The payload has them by their `key`, as `components` in the [discovery payload](#discovery-payload):

| Key | Value | Present |
|---|---|---|
| `platform` | `radio_frequency` | Always |
| `name`, `unique_id`, `entity_category`, `icon`, `enabled_by_default` | As for every component | As for every component |
| `schema` | `transmitter` or `receiver` | Always |
| `command_topic` | `espnow2mqtt/<mac>/set/<key>` | `RadioTransmitter` |
| `state_topic` | `espnow2mqtt/<mac>/event/<key>` | `RadioReceiver` |
| `min_frequency`, `max_frequency` | The `range` in Hz | With a `range` |

A device without radios has no such topic, and the bridge clears it when the last radio goes, and after **Forget device**.

### Update message

A device that takes updates has the component `e2m_update` on the platform `update`. Its command topic is `espnow2mqtt/<mac>/set/e2m_update`, with the payload `INSTALL`. The state is JSON.

| Key | Value |
|---|---|
| `title` | The `product` of the device. An older bridge leaves it out |
| `installed_version` | `<version> (build <build>)`, or `build <build>` without a version |
| `latest_version` | The same for the firmware on the MQTT server, if it is newer |
| `in_progress` | `true` from the install until the device has restarted |
| `update_percentage` | A number, or `null` before the download |
| `release_summary` | Why the last try failed, or empty. While a firmware is offered to an ESP8266, a warning comes first, in an `<ha-alert>` element. Home Assistant shows it before the install |

The component has a `value_template` that changes three of these for people. A `build` that is a time in seconds since 1970, as ESPHome numbers its builds, shows as a date and time in Home Assistant's time zone. If two different builds would show the same minute, both also get the seconds. Other numbers stay as they are. From the install until the download starts, `release_summary` says that the update waits for the device. So read the topic and not the entity if you need the number of a build.

### Download message

What a device says about its download, once, when it has the whole firmware. The device packs the three numbers into the `value` of its last [`Fetch`](#fetch).

| Key | Bits in `value` | Value |
|---|---|---|
| `storing_ms` | 20 to 31, in steps of 100 ms | The time that its flash took |
| `waiting_ms` | 10 to 19, in steps of 100 ms | The time that it waited for data that the bridge didn't have yet |
| `lost` | 0 to 9 | How often it had to ask again, because an answer didn't come or was not complete |

The bridge adds how it sent the firmware. Older bridges leave this out.

| Key | Value |
|---|---|
| `size` | Of the firmware, in bytes |
| `long_fast`, `long`, `fast`, `normal` | How many `Fetch` packets it answered with data in each of the [ways](#long-and-fast) |
| `mbit_11`, `mbit_5`, `mbit_1` | How many packets the radio of the device or the relay confirmed at 11, 5.5 and 1 Mbit/s. Those in [Long Range mode](#long-range-mode) count as 1 Mbit/s |
| `unconfirmed` | How many it didn't |
| `again` | How many of these it had sent before, because the device asked again or the bridge answered a copy |
| `relayed` | How many of the answers went through a relay |
| `packet_us` | How long the bridge's radio needed for a packet on average, in microseconds, with all repetitions |

### Bridge discovery message

The bridge publishes a discovery message for itself before those of the devices. Every device names the bridge in `via_device`, and Home Assistant can link the two only if the bridge exists as a device.

| Key | Value |
|---|---|
| `device` | `identifiers` (a list with the bridge id), `connections` (the bridge's MAC address, so that Home Assistant shows one device for its MQTT and its ESPHome API), `name`, which is `ESP-NOW Bridge`, `model`, which is `espnow2mqtt`, and `sw_version` |
| `origin` | Same as for a device |
| `components` | The components in the next table |

| Key | Platform | Name | Purpose |
|---|---|---|---|
| `connectivity` | `binary_sensor` | Connection | On while the bridge is online |
| `permit_join` | `switch` | Pair new devices | Allows pairing for 120 seconds |
| `pairing_code` | `text`, mode `password` | Pairing code | Takes the code of the next device |
| `last_pairing` | `sensor` | Last pairing result | What happened last, in words |
| `backup` | `sensor` | Backup | How many devices the backup holds, or why there is none |
| `led` | `switch` | LED | Switches the LED on the board, if the bridge knows its pin, from `led_pin` or `color_led_pin` in its YAML or from Home Assistant. Otherwise the component has only its `platform`, which removes an earlier switch from Home Assistant |
| `temperature` | `sensor` | Chip temperature | `temperature` of the [health message](#health-message). It is disabled until somebody enables it. Without a sensor in the chip, the component has only its `platform` |

The unique id of each is `espnow2mqtt_bridge_<mac>_<key>`. The `connectivity` sensor has no `availability_topic`. With one, it would become unavailable when the bridge goes offline and never show that it is off. The others have one each.

### Bridge state message

The message is retained on `espnow2mqtt/<name>/state`, such as `{"permit_join":"OFF","pairing_code":"","last_pairing":"Paired Hall node (246f28a1b2c3)","pairing_result":"paired","pairing_device":"246f28a1b2c3","pairing_error":"","backup":"1 device","backup_state":"on"}`.

`last_pairing` is text for people, and its wording can change. Programs use the other fields:

| Field | Value |
|---|---|
| `pairing_result` | `none`, `paired`, `refused`, `timeout`, or `cancelled` if someone turned pairing off first. A refusal stays when pairing ends without a device |
| `pairing_device` | MAC address of the device in 12 hex digits, or empty |
| `pairing_error` | Name of the error, such as `TooFarAway`, `TooManyDevices`, `NoMemory`, `AlreadyPaired`, `BadVersion`, `NeedsCode` or `TooManyTries`, or empty. Next to `paired`, it says why the entities can't be shown |

`pairing_code` is `set` or empty. The bridge never publishes or logs the code. The text entity needs this state topic, because Home Assistant would otherwise show and record the text that you typed. The bridge forgets the code when **Pair new devices** turns off.

`led` is `ON` or `OFF`, and only there if the bridge has an LED to switch. The bridge keeps it in flash.

`led_pin` and `led_inverted`, such as `8` and `true`, are only there if Home Assistant has set the pin, through the action `set_led` of the bridge's ESPHome API. The bridge saves the pin only after the LED has blinked, so a pin that stops the bridge is gone after the restart. `led_color` is `true`, and only there, for an LED that takes its color as data. The action for it is `set_color_led`.

`antenna_low` and `antenna_high`, such as `[3]` and `[14]`, are only there if Home Assistant has chosen the antenna of a board that has more than one. They are the pins that the bridge holds at that level. The action `set_antenna` tries pins for 60 seconds, and the bridge saves them only if it gets the same action again in that time. So an antenna with which nobody reaches the bridge is not kept.

`backup` is also text for people: `Off` without a backup key, `None yet` on a new bridge, the number of devices, or why the bridge can't use the backup that it found. Programs use `backup_state`:

| `backup_state` | Meaning |
|---|---|
| `off` | There is no backup key |
| `none` | The bridge is new and has found no backup |
| `on` | The backup has all devices |
| `unreadable` | The backup on the broker was made with another backup key |
| `failed` | The backup can't be used or made for another reason |

### Health message

The bridge publishes this 3 seconds after a connect and then every 60 seconds, retained, such as `{"version":"0.2.0","mac":"3485180d0e0f","uptime":5400,"boots":12,"wifi_rssi":-61,"channel":6,"free_heap":143000,"devices":7,"max_devices":64,"max_links":64,"links_version":5,"connections":true,"moves":true,"temperature":42}`.

`uptime` is in seconds. `boots` counts the bridge's starts. `free_heap` is in bytes. `devices` leaves out those that another bridge has paired. `max_links` is there if the bridge can run [links](#links), and `links_version` says which. `connections` is `true` if the bridge follows the [connections](#connections) that somebody chose, and missing in older ones. `moves` is `true` if the bridge can [give a device to another one](#move-to-another-bridge) and take one, and missing in older ones. `temperature` is that of the chip in whole °C, and only there if the bridge can measure it. `long_range` says if [Long Range mode](#long-range-mode) is on, and is missing if the chip or the firmware doesn't have it. `low_power` is `true` if the bridge sends with [low power](#transmit-power), and missing otherwise. `max_channel` is the highest channel that somebody can choose for a bridge on a USB or a network cable. It is missing on Wi-Fi, and in older bridges, which stop at 11. The integration answers each new one with the time.

### Backup message

A bridge with a backup key publishes this text, retained, after every connect and whenever a device is paired or forgotten. [Design](design.md#backup) says when a bridge restores it.

```
"e2m-backup-1:" | base64(salt | ciphertext | tag)
```

The plaintext is the bridge's MAC address (6 bytes), the highest `epoch` that it has reserved or knows from an earlier [move](#move-to-another-bridge) (`u32`), the number of devices (`u8`), and for each device its MAC address (6) and key (16).

```
prefix = "e2m-backup-1:"
salt   = the first 16 bytes of HMAC-SHA256(backup key, prefix | "salt" | 0x00 | plaintext)
key    = the first 16 bytes of HMAC-SHA256(backup key, prefix | "key"  | 0x00 | salt)
```

The ciphertext and its 8-byte tag come from AES-128-CCM with `key`, a nonce of 13 zero bytes, and `prefix` as the additional data. The salt depends on the content, so two different backups never share a key.

A restored bridge first saves the epoch `max(backup, own) + 16777216 + random (24 bits)`, and its next boot adds 1 as always. It removes the discovery message of the old bridge if that had another MAC address.

### Sealed secrets

A bridge with the API of ESPHome takes the MQTT login and the backup key in a sealed form, so that they can be the argument of an action that others can read. [Design](design.md#sealed-secrets) says why.

The action `seal_key` answers `{"key": "<base64>", "mac": "<12 hex digits>"}`. `mac` is the bridge's MAC address, so that the sender knows which bridge it talks to: ESPHome names the actions after the config, which can have any name. `key` is the X25519 public key `R` of a key pair that the bridge has just made. The bridge keeps the pair for one secret and for at most 60 seconds. A new `seal_key` replaces it.

The sender makes its own X25519 key pair with the public key `S`, and seals the secret:

```
mark   = "e2m-sealed-1:"
key    = the first 16 bytes of HMAC-SHA256(X25519(own private key, public key of the other side), mark | R | S)
sealed = base64(S | ciphertext | tag)
```

The ciphertext and its 8-byte tag come from AES-128-CCM with `key`, a nonce of 13 zero bytes, and `mark | purpose` as the additional data. The key is for one secret only, so the nonce never repeats. A secret has at most 1024 bytes.

The sender then runs the action for that purpose with `sealed` as its only argument:

| Action | `purpose` | Secret |
| --- | --- | --- |
| `connect_mqtt_sealed` | `mqtt-login` | The port (`u16`), and then the host, the user name and the password, each as its size (`u16`) and its bytes. An empty host means the machine that Home Assistant runs on |
| `set_backup_key_sealed` | `backup-key` | The backup key as text: 32 random bytes in base64 |

The bridge answers as `connect_mqtt` and `set_backup_key` do. If it can't open the secret, because the key is used or too old, the purpose is another one or a byte changed, it says so and changes nothing.

### Entities that the bridge adds

Every device gets these entities in addition to those in its description.

| Key | Platform | Name | Value |
|---|---|---|---|
| `e2m_forget` | `button` | Forget device | Deletes the device and its key from the bridge, and the device from Home Assistant |
| `e2m_rssi` | `sensor` | Signal strength | `rssi` of the diagnostics message |
| `e2m_loss` | `sensor` | Packet loss | `loss` of the diagnostics message |
| `e2m_route` | `sensor` | Connected through | `route` of the diagnostics message |
| `e2m_last_seen` | `sensor` | Last seen | `{{ now().isoformat() }}`. Home Assistant evaluates it when a diagnostics message arrives, and only then |
| `e2m_start` | `event` | Start | An event with `start` of the diagnostics message as its type, only if the message has it |

### Diagnostics message

The bridge publishes `{"rssi":-58,"loss":3,"route":"Bridge"}` after an accepted packet, at most once per 60 seconds and device. `rssi` is in dBm. `loss` is the share of the device's transmissions that did not reach the bridge, in percent, over about the last 100 to 200. `tries` shows the bridge how often a packet was sent before it arrived. Only the four sends on the bridge's own channel count, because the bridge can't hear the ones of a channel search. A packet that never arrived counts as four. The packets of an update don't count, because there are thousands of them and some try faster ways on purpose. While MQTT is away the bridge measures nothing. Until 20 packets have arrived since the bridge started, `loss` is `null`, because one lost packet would look like a bad connection.

`route` is `Bridge`, or the name of the [relay](#relays) that the packet came through. It is the relay's MAC address if the bridge doesn't know its name. Only then there is also `relay`, which is always the MAC address, such as `"relay":"246f28a1b2c4"`. With two relays in a row, it is the one that the bridge heard, and `"relays":2` says that there are two. The bridge takes that from the `ttl`, which isn't authenticated, so it is only for showing. `"first_relay":"246f28a1b2c5"` is then the other one, if the last relay has said it in a [`Hello`](#hello) within the last 2 minutes. Bridges up to 0.20.0 send neither. `rssi` is then the signal of that relay. `"relay_rssi":-61` says how well this relay hears the device itself, from the relay's last [`Hello`](#hello). With two relays, it is `"first_relay_rssi":-61` and from the first of them, because the device's packet went there. Bridges up to 0.28.1 send `relay_rssi` then too, but it is from the last one. The signal is missing until the relay has said it, and always if the relay is an ESP8266 or runs a version before 0.14.0. `loss` counts only the broadcasts, which are two of the four sends, because a relay can't hear the others.

`"is_relay":true` is there if the device itself is a relay, as far as the bridge knows: it has passed on a packet since its last start, or a `Hello` said that it is one or can pass on [long frames](#relays-and-updates). The bridge sends the message with the next packet of the relay when it learns that, also within the 60 seconds. It forgets it when it restarts, so Home Assistant's integration remembers it. `"long_range":true` is there if the bridge heard the packet from the device itself, in [Long Range mode](#long-range-mode). `"choice_failed":true` is there while the device can't use the [connection](#connections) that somebody chose for it.

`"problem":"it is too large"` is there while the bridge refuses the [description](#description-validation) that a paired device has now, with the reason for a person. Home Assistant goes on with the entities from before, and they get no values. The bridge sends the message right when that begins or ends, also within the 60 seconds. Bridges up to 0.35.0 only write it to their log.

`"awake":true` is there if the device said `listening` in its last [Hello](#hello). Such a device talks to the bridge at least every 60 seconds, so somebody who doesn't hear from it for longer knows that it is gone. After a restart of the bridge, it is missing until the device's next `Hello`.

`"awake_ms":420,"wakes_every_s":600` is there for a device that sleeps, if it said type 4 in the extras of a [Hello](#hello). It was awake for 420 ms each time on average, and woke every 600 seconds. Both are about the wakes since it said so before. `wakes_every_s` is missing until the bridge has heard it twice. The bridge sends the message right after such a `Hello`, also within the 60 seconds. `"wakes":117,"wakes_awake_ms":57020` are the totals that the device said there: how often it has woken since it got power, and for how long in all. They start again from zero after an update, a reset or with a new battery, and the integration goes on from what it knew. The integration takes its average over the last days from them, because one over a few wakes says little if somebody has just tried the button.

`"start":"crash"` is there once, in the message right after a `Hello` in which the device said type 3 in the extras. It is `power`, `reset`, `restart`, `crash`, `watchdog`, `brownout` or `other`. The message is not retained, so who subscribes later doesn't get it. While the bridge has no connection to the MQTT server, it keeps the last reason of each device, and says it with the next packet of that device after the connection is back.

### Log message

The bridge publishes `{"level":"warning","text":"sht4x: No answer"}` to `espnow2mqtt/<mac>/log` for each line of the log that a device says in the extras of a [Hello](#hello). `level` is `error`, `warning`, `info` or `debug`. `text` has no control characters, and nothing that isn't UTF-8. The message is not retained, and no entity reads it. The integration lists errors and warnings in the activity of the ESP-NOW page. While the state of the device's switch `live_log` is `ON`, it also keeps the last 100 lines of any level for the device's page.

### Place message

While somebody looks for a good place for a device, the bridge publishes `{"diagnostics":{"rssi":-58,"loss":3,"route":"Bridge","awake":true},"asked":10,"answers":9,"per_second":2,"fastest":4,"way":null}` to `espnow2mqtt/<mac>/place` after each packet of the device. `diagnostics` is a [diagnostics message](#diagnostics-message).

`ON` on `espnow2mqtt/<mac>/set/e2m_place` starts that, with two questions per second. With `SLOW`, it is one per second, and with `FAST` four. `per_second` says which one it is, and `fastest` what the bridge can do. Bridges up to 0.47.2 send no `fastest` and refuse `FAST`, so Home Assistant's integration sends that only after it saw `fastest`. Bridges up to 0.37.0 refuse `SLOW`, send no `per_second` and ask every 1.25 seconds. It ends 20 seconds after the last of these messages, so Home Assistant's integration sends one every 5 seconds. The bridge also answers each of them with such a message, in which `diagnostics` is `null`. An older bridge doesn't answer.

To try a way for the device, a space and one more word follow, such as `ON 246f28a1b2c4`: the MAC address of a relay with the same bridge, `direct` for the bridge's own radio, or `auto` for any way. `way` says that word, or `null` without one. Then the way that somebody saved for the device under [Connections](#connections) counts. Bridges up to 0.40.0 send no `way` and refuse such a message, so Home Assistant's integration sends one only after it saw `way`. Another way starts `asked` and `answers` again. The bridge saves nothing of this, so 20 seconds after the last message, the saved way counts again.

While somebody tries a way, the bridge answers only the copies that come that way, as with a saved one, but it never pauses. With `tries` of 2 or more, it answers every copy, so no packet gets lost. But only packets that came the chosen way count as an answer and appear in `diagnostics`, so silence means that the way doesn't work.

In that time, the bridge asks a device that said `listening` with a [nudge](#ack), without the usual repetition. The next one follows 500 ms after the last one, 1000 ms with `SLOW` or 250 ms with `FAST`, but not before the device's `Hello`. Without a `Hello`, it follows after 1500 ms, or 750 ms with `FAST`, and the question counts as lost. So a device that says only one `Hello` per second misses none, except with `FAST`. One that says two is just slower than `FAST`. `asked` says how many of the last nudges count, at most 10, and `answers` how many of them a `Hello` followed. If the last packet came through a relay, the relay gets a nudge too, because its `Hello` says how well it hears the device. A device that sleeps gets no nudge, and then `asked` is 0. After a question without an answer, a nudge also goes straight to the device and through the relay that somebody tries, because the way of its last packet may not work any more.

### Call message

`{"action":"light.turn_on","entity_id":"light.desk","data":"{\"brightness\":128}"}`

`data` is a JSON string and not JSON, so a device can't change the structure around it. The Home Assistant package parses it.

### Pictures

The bridge publishes the payload of each [`Picture`](#picture) without its `entity_id`: `crc`, `size` and `offset`, 4 bytes each with the lowest first, and then the data.

Home Assistant's MQTT image needs the whole picture in one message, and the bridge has no memory for that. So the integration puts the pieces together:

1. A piece with the `offset` 0 starts a new picture and drops one that isn't complete.
2. A piece that leaves a gap, or that has another `crc` or `size`, drops the picture.
3. A piece that came before doesn't matter. The device sends one again if it didn't hear the answer.
4. When all bytes are there and the `crc` is right, it publishes the picture on the image topic. The message isn't retained, or each restart of Home Assistant would make it look like a new one.

### Entity removal

Home Assistant 2026.12 keeps a component that a later discovery message leaves out. It removes a component when a message has the component's key with only `platform`, such as `"button":{"platform":"event"}`. See [Device discovery payload](https://www.home-assistant.io/integrations/mqtt/#device-discovery-payload) in the Home Assistant documentation.

Home Assistant identifies a component by its key and its platform. When a new description lacks an old component, the bridge publishes two retained messages to the device's discovery topic, in this order.

1. The removal message. It has each removed component with only its old platform, and every component that stays or is new.
2. The normal discovery message. It is the one that stays retained at the broker.

When an entity keeps its key and moves to another platform, the bridge removes the old component and adds the new one. One message can't do both, because `components` has one entry per key. The new component is therefore only in the second message. `Sensor` and `TextSensor` share the `sensor` platform, so a change between them needs no removal.

The removal message works only while Home Assistant is connected to the broker. If Home Assistant misses it, the old entity stays until you delete it there.

### State and event messages

One report becomes one state message per item that has a state, and one event message per `Event` or `Tag` item and per signal. The state messages come first.

A state message goes to `espnow2mqtt/<mac>/state/<key>`. Its payload is the value as plain text. Each entity has its own topic because a report rarely has every value. With one JSON object for all of them, Home Assistant blanks the text sensors that a report leaves out and logs a warning for every missing value.

| Tag | Payload |
|---|---|
| `Unknown` | `None`, which Home Assistant shows as unknown |
| `Bool` | `ON` or `OFF` |
| `I32` | Number |
| `F32` | Number, in the shortest form that reads back as the same `f32`. NaN and infinities become `None` |
| `Str` | The text. The text `None` therefore also shows as unknown |
| `Enum` | The option at that index |
| `Attributes` | A JSON object with the names of the [attributes](#attributes), such as `{"state":"ON","brightness":128,"color":[255,128,0]}` |

An attribute that is unknown is missing from the object, and `Unknown` makes it `{}`. For a `Vacuum`, an unknown `state` and `fan_speed` are `null`, because Home Assistant keeps the last value of what is missing. The `state` of a `Cover` or a `Valve` is `opening` or `closing` while it moves, and otherwise `open` or `closed`, from its position.

After **Forget device**, or when a new description drops an entity, changes its kind or gives it an `expire_after`, the bridge publishes an empty retained message on the state topic. That removes the old value from the broker. Home Assistant ignores it.

An event message goes to `espnow2mqtt/<mac>/event/<key>` for each `Event` item with an `Enum` tag. Its payload is `{"event_type":"<option>"}`. For a `Tag` item with a `Str` tag, it is `{"tag":"<id>"}`. An item of either kind with the `Unknown` tag sends nothing. For a signal, it is such as `{"modulation":38000,"timings":[9000,-4500,560]}`, without `modulation` if the frequency is 0. For a [radio signal](#radio-signals), it is such as `{"frequency":433920000,"modulation":"OOK","timings":[350,-1050]}`, without `frequency` if that is 0.

Items for `Button` entities are ignored. Mapping fails with `UnknownEntity` when an item's `entity_id` is not in the description. It fails with `BadValue` when an `Enum` index is outside the options, when an `Event` item has a tag other than `Enum` or `Unknown`, or when a `Tag` item has one other than `Str` or `Unknown`.

Example for a report with a temperature of 21.5, motion on, and the `double` event of a button:

```
espnow2mqtt/246f28a1b2c3/state/temperature  21.5
espnow2mqtt/246f28a1b2c3/state/motion       ON
espnow2mqtt/246f28a1b2c3/event/button       {"event_type":"double"}
```
