# How it works

This document explains how espnow2mqtt works and why. The [protocol reference](protocol.md) has the exact byte layouts, validation rules, and discovery mapping.

## The parts

<picture>
  <source media="(max-width: 600px) and (prefers-color-scheme: dark)" srcset="./images/overview-narrow-dark.svg">
  <source media="(max-width: 600px)" srcset="./images/overview-narrow-light.svg">
  <source media="(prefers-color-scheme: dark)" srcset="./images/overview-dark.svg">
  <img src="./images/overview-light.svg" alt="Sensors send readings to the bridge over ESP-NOW, and the bridge passes them on to Home Assistant over MQTT. A lamp that you switch in Home Assistant gets its command the other way.">
</picture>

- **Device.** An ESP32 or ESP8266 that uses the device library. It sleeps, wakes, sends, and sleeps again.
- **Bridge.** An ESP32 that is always on. It runs ESPHome plus this project's external component.
- **Mosquitto.** The MQTT broker that Home Assistant already uses.
- **Home Assistant integration.** Optional, from this repo. It adds the ESP-NOW page, and runs the actions and shares the states that you allow. The blueprint and `mqtt_statestream` below do the same without it.
- **Home Assistant blueprint.** An automation blueprint from this repo that runs actions for a device, with a list of the allowed actions and entities.
- **`mqtt_statestream`.** A built-in Home Assistant integration that publishes entity states to MQTT, retained. The bridge reads entity states from it.

## Data shapes

Six shapes carry everything. The rest of the design follows from them.

| Shape | Lives in | What it holds |
|---|---|---|
| **Device record** | Bridge flash, one per paired device | MAC address, device key, description |
| **Description** | Sent once by the device, stored in its device record | Device name, model, firmware version, expiry time, and a list of entities. Each entity has a 1-byte id, a kind, a key, a name, and optional fields such as unit and device class |
| **Report** | Packet, device to bridge | Pairs of entity id and value, and events |
| **State cache** | Bridge RAM | The latest state or attribute for up to 64 paths that devices asked for |
| **Links** | Bridge flash and a retained message | Which event or sensor sets which control without Home Assistant |
| **Downlink queue** | Bridge RAM, one per device | Commands from Home Assistant that wait for the device's next packet |

Entity kinds in the first version: `Sensor`, `BinarySensor`, `Event`, `TextSensor`, and the controls `Number`, `Switch`, `Select`, and `Button`. A control is an entity that Home Assistant can set. The bridge queues each change for the device.

Each entity also has a key, such as `temperature`. The key names the entity in MQTT topics and in the state JSON, so it is limited to lowercase letters, digits, and underscores. The id is for packets and the key is for Home Assistant.

The 1-byte entity id keeps reports small. A device sends its full description only once. After that, it sends `id: value` pairs, so a report with ten values still fits in one 250-byte packet.

A CRC-16 of the encoded description goes in every packet header. If the bridge lost the description, or the device firmware changed it, the hashes differ. The bridge then doesn't use the report and asks the device to describe itself again. The device sends its description and then the report. A CRC-16 is enough here because the hash only detects change. The tag already stops forgery.

The bridge decodes each description as untrusted input. It rejects bad keys, duplicate ids or keys, a `Select` or `Event` with no options, a `Number` with no range, and unknown kinds. Code after the decoder can then trust the description. The packet format allows a description of about 55 KB. The bridge refuses one over 4096 bytes or 64 entities, so that one device can't fill its memory. 32 devices fit at most.

## Packets

ESP-NOW v1 carries at most 250 bytes. Every device and the bridge use v1 frames, so ESP32 and ESP8266 devices can share one bridge. The one exception is the data of a new firmware: an ESP32 that asks for it gets it in [longer frames](protocol.md#long-and-fast).

| Field | Bytes | Encrypted | Signed | Notes |
|---|---|---|---|---|
| `magic` | 2 | no | yes | `E2`. Lets a receiver drop foreign ESP-NOW traffic fast |
| `version` | 1 | no | yes | Protocol version |
| `type` | 1 | no | yes | See the packet types below |
| `origin` | 6 | no | yes | MAC address of the node that created the packet. A relay doesn't change it |
| `epoch` | 4 | no | yes | Counts the device's cold boots. Saved to flash, so it changes rarely |
| `counter` | 4 | no | yes | Counts packets within one epoch. Kept in RTC memory, so it survives deep sleep |
| `peer_epoch` | 4 | no | yes | The receiver's epoch, as far as the sender knows. Shows that the packet is fresh |
| `desc_hash` | 2 | no | yes | CRC-16 of the device's encoded description |
| `ttl` | 1 | no | no | Hops left. Relays lower it, so it can't be signed |
| payload | up to 217 | yes | yes | Depends on `type` |
| `tag` | 8 | no | n/a | The authentication tag |

That is 33 bytes of overhead, which leaves 217 bytes of payload. `ttl` is the last header byte, so the signed part of the header is one block, bytes 0 to 23. The four pairing packets travel unencrypted and without a tag, so they can carry 225 bytes. The [protocol reference](protocol.md#frames) has the offsets and the payload layouts.

### Packet types

| Type | Direction | Payload |
|---|---|---|
| `PairReq` | device to bridge | Device public key. Sent unencrypted while pairing is allowed |
| `PairResp` | bridge to device | Bridge public key and a proof that the bridge knows the pairing code |
| `CodePairReq`, `CodePairResp` | both | The same for a device with a pairing code, where nobody can try codes against the proof |
| `Describe` | device to bridge | The description, split across several packets if it is too long for one |
| `Report` | device to bridge | Entity values and events |
| `Hello` | device to bridge | "I am awake." Confirms commands and lists the Home Assistant states that the device wants |
| `Call` | device to bridge | A Home Assistant action, its target entity, and its data |
| `State` | bridge to device | Cached Home Assistant states |
| `Set` | bridge to device | Queued commands for the device's controls |
| `Ack` | bridge to device | The counter it confirms, and flags. `State`, `Set` and `Block` start with the same fields |
| `Fetch` | device to bridge | Asks for the next piece of a new firmware, or tells how the update ended |
| `Block` | bridge to device | A piece of a new firmware |
| `Picture` | device to bridge | A piece of a camera's picture. The bridge passes it on at once, because it has no memory for a whole one, and the integration puts them together |

The bridge answers every packet that it accepts with `Ack`, `State`, `Set` or `Block`. A device that has nothing more to say goes back to sleep after the answer. A device that gets no answer resends it. The bridge recognizes the resent packet by its sequence number and answers it again, but doesn't publish it twice. A device that sees "commands waiting" sends a `Hello` and gets the `Set`.

## Delivery

Both sides can lose power at any moment, and the radio loses, doubles and reorders frames. These rules decide what happens then.

**Events and calls: at most once.** A doubled button press toggles a light twice, which is worse than a lost one that you press again. The device keeps one packet in the air and resends it under the same number. It sends the content under a new number only when the bridge says that it did not use the packet.

A reboot of the bridge is the hard case. The new boot doesn't know what the old one published, and it must not say "I did not use this" about a packet that the old one used. So a device drops a packet 3 seconds after it first sent it, and the bridge stays silent for its first 3 seconds. The cost is that an event sent around a bridge reboot is often lost. The device learns that the bridge didn't answer, but not if the event arrived.

**Values: the newest one wins.** A value that waits is replaced by a newer one. Values survive a failed search and go out with the next report.

**Commands: at most once.** The bridge sends the same batch with the same id until the device confirms it. The device saves the id to flash before it applies the commands, so neither a lost confirm nor a power loss applies them twice. A command that crashes the device is not tried again. If the device loses power between the save and the action, that command is lost.

A command also expires, so that an old press doesn't open a valve days later. It lives as long as the device's values do, or for 1 hour if they don't expire. A command for a lock, a garage door, a gate or a robot lives for only a minute. Entities with the entity category `config` are settings and never expire, unless they are a button or something that moves. The bridge keeps them in flash until the device confirms them, so they also survive a restart of the bridge. If the bridge restarts just before a confirm arrives, the device gets the same setting again, which changes nothing. A device that sleeps for longer than an hour needs an expiry time to get its other commands.

**Everything stops.** A device that gets no answer searches all channels for less than 3 seconds and gives up. A device on a battery can then sleep. After a failed search it searches less often.

### Commands and states without a wait

A sleeping device gets its commands when it wakes. A device on mains power can keep its radio on and say so in its `Hello`. The bridge then sends it a nudge when something changes, and the device asks for the news with a `Hello`.

The nudge has no content, and the bridge doesn't push commands directly. So there is one way to get a command and one place that decides if it is new. An attacker who replays a nudge gets a few extra `Hello`s out of the device, at most four per second.

After a bridge reboot, the bridge doesn't know which devices listen until each one's next `Hello`. A command can take up to 50 seconds then.

### Links between devices

A button can control a light without Home Assistant. You make a *link* on the ESP-NOW page: this event of this device sets this control of that device. The bridge then sends the command itself when the event arrives. A sensor can start a link too, when its state changes or when its value passes a limit. The [protocol reference](protocol.md#links) has the format.

- **The bridge does it, not the devices.** Two devices that talk to each other would need a key for each pair and new firmware on both. For the light, a link is a command like any other, so every device can take part as it is.
- **Only a person can make a link.** A device can't ask for one. The link has a mark of the button's key, so whatever pairs under its address later gets nothing.
- **Not for doors.** The bridge refuses to control locks, valves, garage doors and the like through a link, whatever the list says. It also refuses settings.
- **An old press does nothing.** The rules for events stay as they are: recent, and at most once. They also hold for a measurement that passes a limit. The command expires after a minute, also for a device that sleeps.
- **The list is a retained message, and the bridge has a copy in its flash.** Home Assistant can change it while the bridge is off. A bridge that replaces another one gets it with its name. The copy is for a start without the broker. If the broker lost the message, the bridge publishes its copy, so the page always shows what the bridge does.
- **It works without the broker too.** Without MQTT, the bridge doesn't answer, so that no device believes that something was published. For a device in a link it makes an exception, but only for packets that lose nothing by it: the event that starts a link, the values of a sensor in a link, and values that it can publish after the reconnect.
- **What a link turns on, it turns off again.** That is an option for all but toggling. The bridge remembers it in flash, so a restart leaves nothing on. A sensor that falls silent counts as the end, because a fan that runs until somebody notices is worse than one that stops too early.
- **It doesn't fight with anybody.** If the light was on before, or something else sets it in the meantime, the bridge leaves it alone.
- **The first value after a restart starts nothing**, because the bridge can't tell a change from the way things are. What ends by itself is an exception: it follows the sensor, so it has to be as the sensor says.

- **It can look at one more thing first**, such as a light level sensor or the clock. That is for the one wish that nearly every motion sensor brings: the light only when it is dark. If the bridge doesn't know, the link runs, because a light that is on for nothing is better than none. A link that has turned a light on doesn't look again until it is off, or the light itself would make the room too bright for the next motion.

Each link has one trigger, one action and at most one condition. More than that belongs in Home Assistant. A press makes a light brighter by one step. Dimming for as long as you hold a button would need a new command in the devices, or a packet for each step, and a release that gets lost would dim on.

## ESP8266 devices

An ESP8266 can be a device, and it uses the same packets, keys and pairing as an ESP32. It can't be the bridge: its memory is small, and its compiler lacks parts of C++ that the bridge uses.

- **Radio.** Every frame is a broadcast. Into a frame to one address, the ESP8266's SDK writes that address as the BSSID too, and an ESP32 that has joined a router never gets such a frame ([esp-idf#10341](https://github.com/espressif/esp-idf/issues/10341)). A radio doesn't confirm a broadcast, but the bridge's answer does.
- **Crypto.** The ESP8266 has no mbedTLS. Its Arduino core has BearSSL, which has the same AES-CCM, X25519, HMAC-SHA256 and SHA-512. The encryption is not weaker. `make test-esp8266` runs the tests of the crypto and the packets on an emulated ESP8266 processor, with the library that the real chip gets.
- **Random numbers.** Pairing needs a random private key. Espressif doesn't document how good the ESP8266's random numbers are. The library takes them with the radio on, takes 16 times as many as it needs, and hashes them. That is the one place where an ESP8266 rests on less evidence than an ESP32.
- **Stack.** A sketch has 4 KB of stack. X25519 alone needs 2.7 KB, so it runs on the second stack that the core has for BearSSL. So do the hashes that a pairing needs. That takes 6 KB of heap while it runs. The rest of the library uses up to 2.3 KB. `make test-esp8266` measures that on an emulated processor, and fails above 2.7 KB, because ESPHome, the handlers and interrupts need the rest.
- **Flash.** There is no NVS. The epoch and the key are in two sectors of the flash, and each change goes to a new place in both. A sector is erased about once in 90 changes, and only while the other one has the value. So a power loss at any moment leaves the pairing as it was, or as it was about to be. An erase overwrites the old values first, because a power loss can leave some of them readable, and an old epoch must not come back. A sketch has one copy in the sector of Arduino's EEPROM library, where older versions look for it. The other one is in the last sector in front of the file system. ESPHome erases the EEPROM sector with every change of its own settings, so there both copies are in front of the file system. An update leaves these sectors alone. Until 0.30.0 there was one copy, and with ESPHome it was among the settings, so a power loss at the wrong moment made the device forget its bridge.
- **Updates.** There is one place for a running firmware. A new one is written into the free flash behind it, and the bootloader copies it over the old one at the next start. So there is no way back if the new one doesn't work, or if the power fails during the copy. A bootloader of our own could change that, but it would need another first install, and a mistake in it would be worse. So updates are off, and the owner has to accept the risk: ESPHome refuses the config without `accept_risk`, and the library without `accept_update_risk`. The device checks all that it can before the copy: the signature, the SHA-256 of what it received, and then the checksum and the flash size of what it reads back from the flash.
- **Deep sleep.** The timer wakes the chip only if GPIO16 is connected to RST. No other pin can wake it, but a contact from RST to GND can. The chip reports both as the same wake. It can sleep for about 3 hours at most.

## Security

ESP-NOW's own encryption can't be used. It doesn't work for broadcasts, it allows at most 17 encrypted peers, and ESPHome doesn't support it. espnow2mqtt encrypts at the packet level instead.

- **Cipher.** AES-CCM with an 8-byte tag and a 128-bit key. Each device has its own key. ESP32 chips have AES hardware, and mbedTLS provides AES-CCM on both ESP-IDF and Arduino. The library calls it through the PSA Crypto API. ESP-IDF 6 comes with mbedTLS 4, which no longer makes the older `mbedtls_ccm` functions public. mbedTLS 3.6, which Arduino for the ESP32 had until version 3, has the PSA API too. ChaCha20-Poly1305, which EnigmaIOT and Tasmota use, was the alternative. It has no hardware support on the ESP32-C3.
- **What gets signed.** The header fields marked "signed" are authenticated but not encrypted, so the bridge can read `origin` and the counters before it decrypts. `ttl` stays outside the signature so that relays can lower it.
- **Nonce.** A direction byte, `epoch`, `counter`, and four zero bytes. The key belongs to one device, so `origin` would add nothing. The device and the bridge share that key, and the direction byte keeps their nonces apart. A repeated nonce would break the encryption, so the rule is strict: each side commits a higher `epoch` to flash at every boot before it seals anything. The bridge also raises its epoch while it runs. It reserves 256 epochs with one write to flash, and never uses one that isn't reserved. The device library returns the save alone and seals nothing until the next call. After deep sleep, a device continues the counter from RTC memory, and it clears that copy first. A crash after the wake can then only lead to a new epoch.
- **Freshness.** Each packet names the epoch of its receiver, so it can't be older than that epoch. The bridge uses only packets that were made during its current boot, so it doesn't have to save the last sequence number of each device. That avoids flash wear and the gap after a crash.
- **Late packets.** Somebody can keep the bridge from hearing a packet, record it, and send it hours later. So the bridge uses an event, an action or the state of a door, a switch or the like only if its epoch is at most 6 seconds old. Otherwise it answers with a new epoch, and a device that still wants it sends it again. That is one extra exchange for the first press after a while. It takes a few milliseconds, and somebody else can't do it without the key. For a packet that only has numbers from sensors, the limit is an hour, which saves battery. If a number decides something important, send an event with it.
- **Replay protection.** Within one boot, the bridge accepts a packet only if its (`epoch`, `counter`) pair is higher than the last one. An equal pair means that the device resent its packet, so the bridge only answers it again. It records the pair only after the tag verifies, so a forged packet can't move it. A device uses an answer only if it matches the request that it waits for.
- **Device keys.** Pairing creates them. Nothing is typed into a config file.

### Pairing

1. If the device has a [pairing code](#pairing-codes), you type it into the bridge's **Pairing code** field in Home Assistant.
2. You turn on the bridge's **Pair new devices** switch. Pairing stays allowed for 2 minutes.
3. You hold the new device near the bridge and start its pairing mode.
4. The device broadcasts `PairReq` with an X25519 public key, or `CodePairReq` if it has a code.
5. The bridge accepts the request only while pairing is allowed and only if the signal is strong. An ordinary device has to be close for that. This keeps a neighbor's device out, but it isn't [protection against an attacker](#what-this-does-not-protect-against). A device that sends [with low power](protocol.md#transmit-power) says so, and may arrive weaker.
6. The bridge answers with its own public key. Both sides derive the device key from the shared secret, both public keys, both MAC addresses, and the code.
7. The device sends `Describe`, encrypted with the new key. Its entities appear in Home Assistant, and **Pair new devices** turns off.

Both sides keep an older key until the new one has worked. Someone who sends a `PairReq` with the MAC address of your device can't lock it out, because the bridge refuses the address of a device that it has. It also refuses your own device if that lost its key, for example because you erased its flash. **Last pairing result** says so, and after **Forget device** you can pair it again. There is one exception: a device that has sent nothing but its description since it paired may have missed the bridge's answer, so it can try again.

#### Pairing codes

A code can be as short as 6 digits. The device and the bridge use it in [CPace](https://datatracker.ietf.org/doc/draft-irtf-cfrg-cpace/), a password-authenticated key exchange that the CFRG of the IRTF chose for two sides with the same password. As in the exchange without a code, both send an X25519 public key. But they don't start from the fixed base point. They start from a point that a hash makes from the code. Two sides with different codes get different secrets, and nothing that they send tells how the codes differ. So an attacker has to be there and can try one code with each exchange. He can't record something and try the others at home.

- **Few tries.** The bridge gives at most 10 answers while pairing is allowed, and then turns it off. With 6 random digits, that is a chance of 1 in 100,000. A device stops its search after 3 wrong answers. On mains power it waits before it looks again, for 30 seconds at first and up to an hour later, because it could be new for weeks.
- **Standard parts.** X25519 and SHA-512 come from mbedTLS or BearSSL. The map from the hash to the point is Elligator 2 of RFC 9380, which neither has, so it is in `cpace.cpp`. The tests compare all of it with the numbers in the draft and with a second implementation in Python.
- **No way back to the old method.** Before 0.21.0, the bridge's answer had a proof that anybody could try codes against. A bridge now gives that answer only if no code is set. Otherwise an attacker could say that he is an old device, and learn the code of a new one. So a device from before 0.21.0 with a code has to be updated before it can pair with a new bridge. A device that is already paired isn't affected.
- **An old bridge with a new device** still works. The device sends the old request too. That is as safe as it was: a short code is weak until the bridge is updated.

The code never goes back to Home Assistant, into the log, or over the radio.

The **Forget device** button on a device's page removes it. The bridge deletes the device record and removes the device from Home Assistant. If you delete the device in Home Assistant, the integration tells the bridge to forget it. Without the integration, or while the bridge is offline, the bridge doesn't notice and announces the device again after the next reconnect.

### Backup

A bridge with a backup key keeps an encrypted copy of the device keys on the broker, as a retained message. When the board dies, you flash another one with the same backup key. It finds the message, restores the keys, restarts and serves every device. No device has to be paired again.

- **The backup key is 32 random bytes** that live outside the bridge, for example in your ESPHome secrets. The bridge refuses anything shorter, because everybody who can read the broker could try to guess a password. Without a backup key, there is no backup.
- **Only the encrypted form leaves the bridge.** The backup key and the device keys never go into the log or over MQTT.
- **Only a bridge that has never had a device restores.** Once a bridge has paired or restored a device, its own flash counts more than any backup. So an old message can't bring back a device that you forgot. A new bridge doesn't write a backup before that, so it can't overwrite the one that it looks for. If it can't read that one, for example because its backup key is wrong, it moves it to `espnow2mqtt/<name>/backup_old` before it writes its own.
- **The epoch jumps.** The old bridge may have rebooted since its last backup, and the same backup can be restored twice. The new bridge starts at the epoch of the backup plus 2^24 plus a random number below 2^24, so its nonces don't repeat those of the old one.
- **Devices follow by themselves.** A new board has another MAC address. A device sends every second try as a broadcast, so the new bridge hears it. The device saves the new address when it gets an answer that is sealed with its own key.
- **Descriptions are not in the backup.** Each device sends its own again at its first contact. Until then, the bridge knows no controls of that device, so commands for it are lost.

Turn the old bridge off before you start the new one, because a new bridge doesn't restore the backup of one that is still there. If the old board comes back later, it sees that the new one has its devices and deletes its own keys.

Somebody who can write to the broker can replace the message with an older one, and a new bridge would restore that. They could also delete it. If the backup key leaks together with a backup, all device keys leak, and every device has to be paired again.

### More than one bridge

Several bridges can use one MQTT server, for example one for the house and one for the garage. A device belongs to one of them, the one that paired it, until the user [moves it](#move-a-device). Bridges don't talk to each other over the radio, and a device doesn't change its bridge by itself.

**Names.** Each bridge has a name, which is a part of its topics. The first one is `bridge`. After every connect, a bridge asks on its claim topic whether another one has its name. If one answers, the new one takes the name `bridge_` plus the end of its MAC address and restarts. Names from the YAML never change. If two bridges have the same, the second one logs an error, can't pair devices and makes no backup.

- **For the first 3 seconds, a bridge writes nothing that could belong to another one.** That is its state and its backup.
- **The bridge that is there wins.** A second bridge that you plug in for a test can't take the topics of the first.

**Devices.** A retained message on each device's owner topic says which bridge has it.

- A bridge that sees another owner stops announcing the device, but keeps the key. A packet that this key opens proves that the device is still its own, because a device has only one key. Then it takes the device back. So a wrong message on the broker can't cost a device for long. If the other bridge forgets the device, this one erases the key. In flash, the copy has no description, so a bridge that was off at that moment can't show the device again either.
- If the other bridge has the same key, it got it from a backup. Two bridges with one key could repeat nonces, so the one with the lower epoch deletes its copy. The epoch jumps with a restore, so that is always the old board.

The owner message has a mark that differs for each key. It is a part of an HMAC with the device key, which is random, so the mark tells nothing about the key.

#### Move a device to another bridge {#move-a-device}

The bridge of the device gives the key to the other one over the broker, encrypted with the [backup key](#backup) that both have from Home Assistant. For the device, it is as if a new board had restored a backup: it searches for the bridge that answers with its key. So a device needs no new firmware for it, and nobody has to press its button. The [protocol reference](protocol.md#move-to-another-bridge) has the messages.

A new pairing would also move it, and the page could start one on both sides. But then a stranger nearby could take part for as long as pairing is on, a device with a pairing code would need it again, and a device that sleeps or whose firmware is older would need its button. A device that doesn't reach the new bridge would then have none.

- **Only the bridge of the device can start it.** Its key is nowhere else. The other bridge takes a device only if it has just said that it is ready.
- **Who reads the broker learns nothing new.** The message is encrypted as the backup is, and the broker has the same keys in there. It has another prefix, so neither one can be taken for the other.
- **An old message is of no use.** Each one has the random number that the new bridge has just sent, counts once, and is too old after 15 seconds. A repeated one can't bring back a device that you forgot.
- **Who writes to the broker can move devices, but only between your own bridges.** A bridge without the backup key can't read the message. That is less than such a person can do already, such as control or forget every device.
- **Nonces don't repeat.** The old bridge is silent for the device before it gives the key away. If it doesn't hear that the move worked, it goes on, while the new bridge may have the key too. So the new one starts at least 2^20 epochs higher. The old one saves that epoch before it gives the key away, and the backup has it too. So if you then move the device to a third bridge, that one starts above both, and the last move wins. The old one deletes its copy as soon as it hears of the other. A move back works in the same way, so the epoch only goes up. There is room for at least 2000 moves of the devices of one bridge.
- **The distance is large, but not endless.** An epoch lasts at least 3 seconds, also if somebody repeats old packets to use them up. So the old bridge needs more than 36 days or 4000 restarts without the broker to come to the epoch of the new one.
- **The bridges trust only each other.** Both messages with the epochs are encrypted, so nobody else can use the epochs up with a high number. Only the first answer counts, and the old bridge is silent for at most 9 seconds, so nobody can keep it silent with more of them.
- **A bridge that can't open its backup takes no device.** The first one would replace that backup, and the devices in it would be lost for somebody who still finds the key.
- **An event counts once.** The old bridge waits until every packet that it has accepted is too old for the new one.
- **It fails to the safe side.** The old bridge deletes its key only after the new one has saved it and says so. A power cut or a lost message at any moment leaves the device with one of them.
- **A device that doesn't reach the new bridge goes back.** Its search passes the channel of the old bridge first. That one still has the key in RAM for this, hears that the device finds nobody, and asks for it. The new bridge agrees only if it has never heard the device, so a message from somebody else can't take it away.

The key stays the same, and so does what you allowed the device in Home Assistant. If somebody else may know the key, pair the device again instead. Commands that wait for the device are lost with a move, but settings go along.

### Firmware updates

A firmware travels over the broker and the bridge, and a device trusts neither of them. The owner signs each firmware, and the public key is in the firmware that already runs. So a stolen broker password or a hacked bridge can't put its own firmware on a device. [Update a device](updates.md) shows the steps, and the [protocol reference](protocol.md#firmware-updates) the packets.

- **The device checks before it writes and before it starts.** First the signature over the product, the build number, the size and the SHA-256, then the SHA-256 of what it wrote. Only after that does it choose the new partition.
- **Builds only go up.** An old signed firmware with a known hole can't come back over the air.
- **On an ESP32, a new firmware must prove that it can get the next one.** Until the bridge has answered it, any restart brings the old one back. A firmware without radio would otherwise need a cable, and the device may be on a roof. An [ESP8266](#esp8266-devices) can't do this, so its updates are off until the owner accepts the risk.
- **The user starts it.** A battery device spends energy on the download, so the bridge never starts one by itself.
- **The blocks are on the broker, not in the bridge's flash.** The bridge has no room for a second firmware next to its own. It holds three blocks of 2000 bytes in RAM.
- **The firmware isn't encrypted.** Whoever can read the broker can read it, with everything that is compiled into it, such as the pairing code or the code of an alarm.

**Who signs.** The owner chooses between two places for the private key:

- **Home Assistant** makes the key when the owner asks for it, keeps it in its own storage, and signs a file that an administrator drops on the page. This is the easy way. It means that whoever controls Home Assistant, or has a backup of it, can put firmware on the devices. They could already control every device before, but not change its code.
- **The owner's computer**, with `tools/ota.py`. Then a hacked Home Assistant can only offer firmware that the owner signed.

The bridge never has the key. The page doesn't sign in the browser, because browsers allow that only over HTTPS, and most people open Home Assistant at home without it.

The signature is ECDSA with P-256, because the crypto libraries of every ESP32 and of the ESP8266 have it. An Ed25519 signature would be shorter to handle, but mbedTLS can't check one.

### Updates of the bridge {#updates-of-the-bridge}

A bridge that was installed from the browser gets its updates from this project's website. GitHub signs that firmware when it makes a release, and the bridge checks the signature before it starts the new firmware. So a changed website or a changed download can't put other firmware on a bridge, which has the keys of all its devices and the login for MQTT.

- **The signature is behind the firmware, in the same file.** The chip ignores what follows a firmware. So the file is also right for an older bridge, which gets its first signed update like any other. And an older Home Assistant integration can send it over a USB cable, because it doesn't have to know about signatures.
- **One check for every way in.** ESPHome writes a new firmware to the free half of the flash, and then calls one function to start it with the next restart. The bridge's check is in front of that function, for Wi-Fi, a network cable and USB. A power loss at any moment leaves the old firmware running. The bridge also erases the start of a firmware that it refuses.
- **No way back to an old one.** The version is part of what is signed, and a bridge refuses a lower one than its own. So an old firmware with a known hole can't come back from the website. When a bridge changes between Wi-Fi and USB and the new firmware doesn't get through, it still goes back to the one before. That one is in its flash already and was in use, so nothing checks it. As soon as another download starts to overwrite it, the bridge forgets this way back.
- **Two keys.** Each bridge knows two public keys, and one signature is enough. GitHub has the private part of the first one, in a place that only the release job can use, and that job runs nothing from outside the project. The maintainer has the second one, which GitHub never sees. If the first one is lost or stolen, the next release is signed with the second one and brings a new pair, and no bridge needs a cable. The release fails if its key is one that any released bridge doesn't know.
- **The check can't lock a bridge out.** Each time it starts, the bridge also checks the firmware that runs. If that one has no right signature, somebody built it without the project's key, or the check itself doesn't work. Then the bridge installs any update, and its log says so. If that check ever crashes, the next start goes on without it. An attacker can't use this: a firmware without a right signature would have to be on the bridge first, and the check is over before the bridge is in the network, so nobody can disturb it from there.

A bridge that you build in ESPHome checks nothing here. It gets its updates from your ESPHome, which has its own password or key for that.

The signature is the same as for [a device](#firmware-updates), because it works on every chip. ESPHome can check signed updates too, but how depends on the chip. The first ESP32 needs another kind of signature than an ESP32-S3, and there it can't know a second key.

### Secrets from Home Assistant {#sealed-secrets}

A bridge on Wi-Fi gets two secrets from Home Assistant: the MQTT login and the [backup key](#backup). Home Assistant's integration for the bridge sends them as actions of ESPHome, such as `esphome.espnow2mqtt_0d0e0f_connect_mqtt_sealed`. Home Assistant tells every integration and every automation which actions run, with their arguments. So the secret is sealed for the bridge before it becomes an argument.

- **The bridge makes a key for one secret.** The action `seal_key` answers with a new X25519 public key. The integration makes a key pair too, and seals the secret with the key that both sides get from the two. The exact form is in the [protocol](protocol.md#sealed-secrets).
- **The key works once, for a minute.** After the next sealed secret, or after 60 seconds, the bridge has forgotten it. A recorded action is of no use later.
- **A secret says what it is for.** A sealed backup key can't be given to the bridge as a login.
- **Nobody proves who they are.** This keeps the secret from everything that only reads along. It is not a login: whoever can run actions of the bridge can give it a broker of their own, with or without a seal. That is what the encryption key of ESPHome is for.

The actions `connect_mqtt` and `set_backup_key`, which take the secret as it is, stay. They are for **Developer tools > Actions** and for a setup [without the integration](integration.md#without-the-integration).

### What this does not protect against

- **Mistakes in the design.** Nobody outside the project has reviewed it yet. Don't use it for locks, alarms or anything that can hurt someone.
- **A new device takes any bridge.** A device without a pairing code pairs with whatever bridge answers it, also with one that isn't yours. For a mains device that is new or forgotten, that can be at any time. A lock or a garage door would then open for a stranger, and an alarm would show him its state. Give those a pairing code. ESPHome and the library warn if they have none.
- **A second bridge knows nothing about the devices of the first.** While **Pair new devices** is on there, a nearby attacker can pair under the address of a device that your other bridge has. That one then gives the device up. Home Assistant asks again for everything that you allowed the device, because the key is another one. Your device takes its place back with its next packet.
- **Open pairing trusts the moment.** Without a code, an attacker who is active on the radio during those seconds can sit in the middle or pair in place of your device. Later eavesdropping doesn't help him. Look at **Last pairing result** after you pair a device.
- **A strong signal proves nothing.** While pairing is allowed, an attacker far away can send with more power or a better antenna. He can also say that his device sends with low power, because nobody can check that before the pairing. Only a code keeps him out.
- **A code that others know or guess.** An attacker who tries `123456` first gets in if that is the code, so make it random. It is in the device's firmware, so whoever holds the device can read it. With a bridge from before 0.21.0, a code needs 16 random characters.
- **A relay can drop packets.** Somebody who takes over a relay can drop the packets of the devices behind it, but not read or change them, repeat them with an effect, or make an event act more than 6 seconds late.
- **Metadata is visible.** Everybody in range sees the MAC addresses, the packet types and sizes, the counters, the description hash, and when a device talks. A button press is easy to recognize.
- **Jamming works.** An attacker can block the channel. Devices then give up and events are lost. A device that is always on becomes unavailable after 5 minutes. A sleeping one keeps its last state in Home Assistant, unless the description has an expiry time.
- **Keys are in plain flash.** Someone who holds a device or the bridge can read its keys, unless you turn on flash encryption. A device's key opens only that device's packets. The bridge has all keys.
- **No forward secrecy.** Someone who records packets and gets the key later can read them.
- **The broker is trusted.** Anyone who can publish to `espnow2mqtt/#` can control the devices and permit joining. Use a separate MQTT user with access rules.
- **A new bridge is trusted when Home Assistant first connects it.** Home Assistant finds it in your network and gives it [the MQTT login for bridges](integration.md#mqtt-login) after you agree. Another device in your network could pretend to be a new bridge, and would then get that login. Agree only when you have just installed a bridge. The integration keeps that login in its config entry, as Home Assistant's own MQTT integration keeps its login, and reads nothing from that integration.
- **A bridge on a USB cable uses the MQTT connection of Home Assistant.** So Home Assistant passes on only the topics that a bridge needs: `espnow2mqtt/…`, `statestream/…` and the discovery of its own devices. Within those, it can do what every bridge can.
- **Whoever takes over the project on GitHub.** The [signature of the bridge's updates](#updates-of-the-bridge) protects against a changed website or download, but GitHub has one of the keys. The Home Assistant integration comes from GitHub too, without a signature. The first installation from the browser isn't checked either, because a new board has no key yet. And a changed website could still offer a bridge the signed firmware of another kind of bridge, such as the one for USB. The bridge would then need a cable, but nobody would get its keys.

### Known gaps in delivery

- A reboot of the bridge drops the commands that wait for devices.
- Presses of one `Button` entity that wait together become one press.
- The bridge watches 64 paths. If devices ask for more, the oldest ones fall out, and each new question starts with "no value yet".
- The bridge answers a device before the broker has confirmed the message. If MQTT stays away for more than 30 seconds after that, the bridge drops events and calls that it still holds, because an old button press must not act late.
- An event or a call gets lost if the connection to the broker has died and the bridge hasn't noticed yet, which can take half a minute. The bridge doesn't use QoS 1 against that, because it can deliver a message twice. Values are not lost: the bridge publishes the newest ones again after it reconnects.
- One subscription is enough for all controls of a device. Only a bridge on a USB cable with an older version of the integration needs one for each. It subscribes to at most 352 topics, with two more for each device, 64 for the paths that the devices watch and a few of its own, and logs those that it can't subscribe to.
- Don't publish commands with the retain flag. The bridge clears retained messages on a command topic before it subscribes, but one that arrives while the bridge runs is repeated after the next reconnect to the broker.

### When the bridge's flash fails

- **It can't save the epoch.** The bridge doesn't start, because its nonces would repeat.
- **It can't save a new pairing.** The bridge doesn't answer the device and restarts. The old pairing stays valid.
- **It can't save a changed description.** The bridge keeps running and asks the device again after the next boot.
- **It can't save a setting that waits for a device.** The device still gets it, unless the bridge restarts first. The log says so.
- **It can't erase a forgotten device.** The bridge restarts, and the device stays visible so that you can forget it again.
- **The epoch is gone but keys are left.** The bridge erases all keys. It restores them if there is a backup, and otherwise every device has to pair again.

If the power or the broker connection fails between erasing a device and telling Home Assistant, the device stays visible in Home Assistant. Pair it and forget it again, or delete it there.

## MQTT topics

`<name>` is the name of the bridge, `bridge` unless there are [several](#more-than-one-bridge). `<mac>` is a MAC address in 12 hex digits.

| Topic | Direction | Retained | Payload |
|---|---|---|---|
| `espnow2mqtt/<name>/availability` | bridge to HA | yes | `online` or `offline`. The broker publishes `offline` as the bridge's last will |
| `homeassistant/device/espnow2mqtt_<mac>/config` | bridge to HA | yes | Device-based discovery. One message holds the device and all its entities, with `via_device` set to the bridge |
| `homeassistant/device/espnow2mqtt_bridge_<mac>/config` | bridge to HA | yes | Discovery of the bridge itself, with its pairing controls |
| `espnow2mqtt/<mac>/state/<key>` | bridge to HA | if it can't expire | The value of one entity, as text |
| `espnow2mqtt/<mac>/event/<key>` | bridge to HA | no | `{"event_type": …}` |
| `espnow2mqtt/<mac>/set/<key>` | HA to bridge | no | New value for a control. Queued for the device |
| `espnow2mqtt/<mac>/update` | bridge to HA | yes | Which firmware the device has, which one is offered, and the progress |
| `espnow2mqtt/<mac>/download` | bridge to HA | no | Where the time of a download went |
| `espnow2mqtt/firmware/<product>/…` | HA or `tools/ota.py` to bridge | yes | The signed firmware, in blocks of 2000 bytes |
| `espnow2mqtt/<mac>/call` | bridge to HA | no | `{"action": …, "entity_id": …, "data": …}`. The integration or the blueprint runs it |
| `espnow2mqtt/<mac>/picture/<key>` | bridge to HA | no | A piece of a picture |
| `espnow2mqtt/<mac>/image/<key>` | HA to HA | no | The whole picture, from the integration |
| `espnow2mqtt/<mac>/reachable` | bridge to HA | yes | Whether the bridge still hears the device |
| `espnow2mqtt/<mac>/diagnostics` | bridge to HA | no | Signal strength, packet loss, the relay and how well it hears the device. Its arrival sets "last seen" |
| `espnow2mqtt/<name>/state` | bridge to HA | yes | Pair new devices, whether a pairing code is set, and the last pairing |
| `espnow2mqtt/<name>/backup` | bridge to itself | yes | The encrypted [backup](#backup) of the device keys, if the bridge has a backup key |
| `espnow2mqtt/<name>/backup_old` | bridge | yes | A backup that a new bridge couldn't read |
| `espnow2mqtt/<name>/set/<key>` | HA to bridge | no | Pair new devices, the pairing code and the LED |
| `espnow2mqtt/<name>/health` | bridge to HA | yes | Version, uptime, signal strength, free memory and chip temperature |
| `espnow2mqtt/<name>/connections` | HA to bridge | yes | Which devices should use one relay or none, see [Relays](#relays) |
| `espnow2mqtt/<name>/links` | HA to bridge | yes | What the bridge does by itself after an event or a measurement, see [Links between devices](#links-between-devices) |
| `espnow2mqtt/<name>/claim` | bridge to bridges | no | Whether the [name](#more-than-one-bridge) is taken |
| `espnow2mqtt/<name>/move`, `…/move_result` | bridge to bridges, bridge to HA | no | [A device that moves](#move-a-device) to another bridge, and what came of it |
| `espnow2mqtt/<mac>/owner` | bridge to bridges | yes | Which bridge has the device |
| `statestream/<domain>/<object_id>/…` | HA to bridge | yes | Entity states from `mqtt_statestream` |

Each `Event` entity gets its own event topic, because Home Assistant's MQTT `event` platform reads one topic per entity.

Home Assistant doesn't drop an entity when a new discovery message leaves it out. When a device's new description lacks an entity, or moves it to another platform, the bridge first publishes a message that [removes the old entity](protocol.md#entity-removal).

The description carries an expiry time in seconds, and the discovery config of each sensor and binary sensor sets `expire_after` from it. Those are the only MQTT platforms that accept `expire_after`. The entity becomes unavailable when its reports stop. A door contact reports only when the door moves, so a device that is always on repeats its binary and text sensors after half of that time.

It repeats everything else once an hour, because a broker can lose what it retained. A Mosquitto without `persistence true` does so at every restart, and then Home Assistant wouldn't know if a lamp is on until somebody switches it. A sensor with an expiry time is the exception. It reports each time it measures, so one that stops has to expire.

It also repeats everything as soon as it notices that the bridge has started again, is another one or has forgotten it. The bridge forgets the values of a device with the device. And without MQTT, it confirms values that it has only in RAM. A jump of the bridge's `epoch` shows a new start, because the next boot goes on above all 256 epochs that the last one had reserved.

The bridge also says when a whole device is gone, on its `reachable` topic. A device that is always on is gone after 5 minutes of silence, because it says `Hello` every 50 seconds. A sleeping device is gone after its expiry time. Without one it never is, because a door contact can be silent for months and still work. The message is retained, and it also says if the device is always on, so a bridge that restarts knows which silence means something. A bridge first listens for as long again after each connect, so its own absence makes no device look gone.

When a device is gone, Home Assistant shows its entities as unavailable, except for these:

- The entities that the library adds. They say since when, and **Forget device** must work then.
- An `Event`. Its last press would come back with the device and could start an automation again.
- A `Presence`, which has its own rules.

The bridge retains every value that doesn't expire, so Home Assistant has it again right after a restart. That includes everything that Home Assistant can control. It doesn't retain a value that expires, because Home Assistant would count its time from the restart and show an old value as new. Home Assistant restores such a value by itself if it changed within the expiry time. Otherwise the entity is unavailable until the next report. The bridge removes the retained values when you forget a device or when a new description drops the entity.

## Actions by name

The bridge doesn't know Home Assistant actions. It publishes each `Call` to `espnow2mqtt/<mac>/call`, and the integration or the blueprint runs it. Both first check if you allowed that action for that device.

The allowlist lives in Home Assistant, not on the bridge. Anyone who forges a packet would still need the device key. The allowlist limits the damage from a stolen or broken device.

There are two lists, and a call needs one of them.

- **With an entity:** both the action and the entity must be allowed.
- **Without an entity,** such as `script.good_night` or `notify.phone`: the action must be in a separate list, which is empty by default. An action that is allowed with an entity isn't allowed without one.

The device chooses the data of a call. The integration and the blueprint refuse data that names a target. With an entity, that is a target key at the top level, such as `area_id`. Without an entity, no list limits what the action reaches, so they also refuse such a key at any depth, any key that ends in one, such as `door_entity_id`, and the keys `entities` and `targets`. The rest of the data can still matter to an action, such as the text of a message. So a list without entities should only have actions that can do no harm with any data.

## The library

The bridge and the device are two classes without radio, flash, MQTT or a clock. They get events and the time, and return a list of effects such as "save this", "publish this" and "send this frame". The caller carries them out in the order of the struct's members, and saving comes first.

That makes the same code run in ESPHome and in a test on a PC. The simulation in `test/host/sim` runs a real bridge and up to four real devices over a radio that loses, doubles, delays and reorders frames. An attacker replays what he recorded, and holds packets back to send them later. Every node reboots and crashes at any point, also between two effects. In half of the runs, some devices reach the bridge only through relays. After each step, the test checks the promises of the [Delivery](#delivery) and [Security](#security) sections.

## Wi-Fi or USB {#the-two-builds}

The bridge is an ESPHome component. It reaches Home Assistant in one of two ways, and the rest of it is the same for both. The option `connection` chooses one when the firmware is built.

**Wi-Fi.** The bridge joins Wi-Fi and talks to Mosquitto through ESPHome's `mqtt:` component.

- ESP-NOW must use the router's Wi-Fi channel. Devices find the bridge by probing each channel and remember the channel in RTC memory. Fix the router's 2.4 GHz channel so that devices rarely search.
- The bridge needs `power_save_mode: NONE`. Wi-Fi modem sleep drops ESP-NOW packets.

**USB.** The [bridge plugs into the computer](usb.md) that runs Home Assistant and never joins Wi-Fi, so its channel stays the same.

- Home Assistant's ESP-NOW integration opens the port. The bridge asks it to publish and subscribe, and it does that through the connection of Home Assistant's MQTT integration, so the bridge needs no login. That connection has no last will for the bridge. The integration says `offline` when the bridge or Home Assistant goes, and after a start if a bridge that the broker still calls online hasn't come back within 90 seconds. So on MQTT, both kinds of bridges look the same, and the integration knows nothing about the devices' packets.
- The bridge shares the port with ESPHome's log. Its messages are in frames between zero bytes, encoded with COBS and checked with a CRC-32. What is outside of them is the log.
- Both ends number their bytes, confirm what arrived, and send the rest again. A serial line has no flow control, so at most 2 KB are on their way.
- Each start of either end begins a new session. After 10 seconds without a frame, the other end is gone.
- [`usb_link.h`](https://github.com/shakogegia/espnow2mqtt/blob/main/lib/espnow2mqtt/src/espnow2mqtt/usb_link.h) describes the format.

**From one to the other.** Each connection has a firmware of its own, and the bridge has room for two. Before it changes, it saves which half of the flash has the old one. The new firmware goes back to it if it hasn't been on MQTT within 5 minutes, and forgets it after a minute on MQTT. So a wrong Wi-Fi password or a bad cable can't make a bridge unreachable. The password for the Wi-Fi goes over the cable to the new firmware, with [Improv](https://www.improv-wifi.com/serial/).

## Relays

A relay passes on the packets of devices that are out of the bridge's range. Any device on mains power can be one: it keeps its own entities and its own pairing, and you turn on an [option](relay.md). It has worked on a real ESP32-S3 and a real ESP8266, and the simulation tests it with lost packets.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/relay-dark.svg">
  <img src="./images/relay-light.svg" alt="A far device reaches the bridge over ESP-NOW, through a relay between them.">
</picture>

**What stays the same.** The far device needs no new firmware. Since the first version, it sends every second try as a broadcast with a `ttl` of 2, and it takes an answer from any radio if its own key opens it. Two relays in a row work, and not more.

**What a relay can't do.** It has no key but its own, so it can't read or change what it passes on. It only lowers the `ttl`, which isn't signed. If it holds a packet back, repeats it or sends it late, that is what an attacker in range can do too, and the rules about late and repeated packets in [Security](#security) cover it.

**How it passes frames on**

- **To the bridge directly, if it can.** A radio confirms a frame to one address and repeats it if it gets lost. The relay knows from the answers to its own packets if it is in the bridge's range. If it isn't, it broadcasts for the next relay.
- **For its own bridge.** With [several bridges](#more-than-one-bridge), a relay hands the packets of all devices to the bridge that it is paired with, and that one ignores devices that it doesn't know.
- **Answers are broadcasts.** A packet from the bridge doesn't say for which device it is. Only the key tells.
- **The bridge answers the radio that it heard.** So the answer goes back through the same relay, and nudges go through the one that brought the device's last packet.
- **It says how well it hears the devices.** The bridge can measure only the relay. So the relay adds the signals of the devices to the `Hello` that it sends every 50 seconds anyway, and needs no extra packet.
- **It says which relay was before it.** Nothing in a packet names a relay, and the bridge hears only the last one. That one adds the other to its `Hello`, for the devices whose packets passed two.
- **No circles.** A relay sends on the same frame at most once per 50 ms, and never one with a `ttl` of 0. It can't drop a frame for longer, because a device sends it again when an answer is lost. A relay in the bridge's range ignores the answers that other relays send on, because it gets its own.
- **Silent when nobody needs it.** The first try of a device goes to the bridge's address, and no relay hears it. Only a device that gets no answer broadcasts. An [ESP8266](#esp8266-devices) always broadcasts, so a relay near it also passes on what the bridge already heard. The bridge ignores the copy, or answers it with one more small packet. During an update, it answers only one of them, because five more packets would hold up the next answer.
- **No threshold for the signal.** An earlier version of this design ignored frames with a weak signal. But a far device may have only a weak link, and the devices that need no relay rarely broadcast.
- **Both ways at once for a weak signal.** A device that needed a relay goes on with broadcasts until the bridge itself has answered eight packets in a row. The bridge and the relay can both hear a broadcast, so the device doesn't have to know which way is better, and nobody measures or sets anything. With a single answer as the limit, as it was at first, a device with a weak signal went back and forth. In a simulation where the bridge misses 50% to 70% of its broadcasts, it now has to send again only about a third to half as often, and is awake for up to 40% less time. The price is up to one more frame in the air per packet, because the relay passes on more of them. If the relay is off, one or a few packets are enough to go back.
- **A choice is a wish.** Somebody can [choose](relay.md#choose) the bridge or a relay for a device. The device doesn't know about it, because it takes the way that its answers come on: the bridge uses the first copy of a packet, but answers only the one that came the chosen way. If that copy doesn't come, it answers the third try of the device on any way. So a relay that is off costs a little time and no packet.
- **An update stays on one way.** Between two relays and a bridge that hears a device only now and then, the way of each packet is a matter of luck. When the bridge answered each one on the way that it came, an update kept going back to the weak direct way, and lost most answers there. A device needed 40 seconds for 3% of a firmware like that, and other tries failed. Now the bridge keeps to one way until it has trouble there. It begins with the direct one, because only that can be fast. In a simulation where 90% of the direct packets get lost, the update takes about a quarter of the time.
- **A device that sleeps is never a relay.**

**Pairing needs the bridge.** A relay doesn't pass on `PairReq` and `PairResp`. The bridge accepts only a device with a strong signal, and through a relay it would measure the relay. Then anybody near a relay could pair. So pair a device next to the bridge, and then take it to its place.

**What it costs**

- Every packet and every answer takes the air twice, or three times with two relays.
- A device from before version 0.4.0 first tries the bridge's address, so it is awake about 50 ms longer for each packet. A newer one remembers that it needs a relay and starts with a broadcast. The bridge also hears these broadcasts and answers them, so the device notices when it is in range again.
- A broadcast is not confirmed by the radio, so more packets get lost than on a direct way of the same quality. The device sends them again.
- When a relay loses its power, the devices behind it can't reach the bridge, unless another relay is in range.
- When the router changes its Wi-Fi channel, the relay has to find the bridge first, and then the devices behind it can. Until then they give up and try again later.

## ESP-NOW Long Range mode

Every ESP32 with Wi-Fi but the ESP32-C2 has Espressif's Long Range mode. Espressif says that it reaches [2 to 2.5 times as far](https://docs.espressif.com/projects/esp-idf/en/v5.3/esp32/api-guides/wifi.html) as 802.11b. Both ends must turn it on. [Extend the range](range.md#long-range-mode) shows how to use it, and the [protocol](protocol.md#long-range-mode) says who sends in which mode.

- **It is off until somebody turns it on**, for the bridge and for each device. Packets are in the air for about four times as long, so it costs battery and air time, and it is only useful for a device that is out of range otherwise.
- **The bridge hears both modes at once**, so all other devices stay as they are. Its Wi-Fi stays 802.11b/g/n for the router.
- **A bridge that can't come back turns it off.** Some routers may not like a station with this mode. The bridge keeps it only after it has reached MQTT with it, and otherwise turns it off after 5 minutes.
- **The frame says its mode**, in a bit that isn't signed. What the radio says about a frame differs from chip to chip, so the bridge can't always get the mode from there. Somebody who changes the bit can only make one answer go out in the wrong mode, which is the same as disturbing the radio.
- **The device finds out by itself which mode works.** So the order of the steps doesn't matter, and turning it off for the bridge doesn't lose a device that is close enough.
- **An update stays in the mode of the device.** Long and fast frames don't exist in Long Range mode, so it takes several times as long.
