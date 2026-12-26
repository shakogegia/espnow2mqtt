# Use a relay

A device that is too far from the bridge can reach it through another device. That one is a **relay**: it does its own work, such as a smart plug halfway, and also passes on what the far device sends.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/relay-dark.svg">
  <img src="./images/relay-light.svg" alt="A device that is too far for the bridge sends to a relay, and the relay passes it on to the bridge.">
</picture>

Devices find a relay by themselves, and there are no routes to set up. A device uses one only when the bridge doesn't answer. For a place with many devices, [another bridge](range.md#relay-or-bridge) is better.

## Set it up

Any device that is always on mains power can be one. You turn it on with one option.

1. Add the option to a device that never sleeps, and install it:

<!-- tabs -->

```diff [ESPHome]
 espnow2mqtt_device:
+  relay: true

 switch:
   - platform: gpio
     name: Plug
     pin: GPIO26
```

```diff cpp [Arduino]
 e2m::Esp32Device device({
     .name = "Plug",
+    .stays_awake = true,
+    .relay = true,
 });
```

<!-- /tabs -->

2. Pair the relay and the far device next to the bridge. Pairing doesn't work through a relay.
3. Put the relay where it still reaches the bridge, and the far device where it reaches the relay.

**Connected through** on the far device's page now shows the relay's name instead of `Bridge`. **Signal strength** is then that of the relay.

On the **ESP-NOW** page, **Connections** shows which device goes through which relay, and how well the relay hears it. So you can see if the far device is in a good place. For this, the bridge and the relay need version 0.14.0 or later. The far device needs no new firmware. The number can take a few reports to appear, and an ESP8266 as the relay can't measure it.

## Is it a mesh? {#mesh}

It does what most people want from a mesh, but it is simpler:

| | With relays here |
|---|---|
| Devices find their way by themselves | Yes |
| Commands and [updates](updates.md) work through a relay | Yes, but updates take longer |
| If a relay is off, another one in range takes over | Yes |
| A relay can read what it passes on | No, each device has its own key |
| Relays in a row | Two at most. To go farther, [add another bridge](another-bridge.md) |
| Every device passes on packets | No, only the ones where you turn it on. Devices on a battery can't |
| Devices talk to each other | No, only with the bridge |

## When a device uses the relay {#when}

**A device uses the bridge directly whenever the bridge answers it,** even if the signal is weak and a relay is closer. It goes through the relay only when no answer comes. So a device at the edge of the bridge's range can change between the two.

A weak signal alone is no problem. Look at the packet loss on the **ESP-NOW** page: if it is low, leave the device where it is. If it is high, move the device a little. Closer to the bridge, it gets a better signal. Farther away, where the bridge doesn't reach it any more, it stays with the relay.

**If the relay is off,** it depends on where the device is:

- **In range of the bridge or of another relay,** it uses that by itself, also if the relay went off while the device slept.
- **Out of range of both,** it tries again later. Its newest values arrive when the relay is back. An event, such as a press of a button, is lost, because a late one could switch something when nobody expects it.

## Good to know

- The far device needs no new firmware. With version 0.4.0 or later it is awake for a shorter time, because it remembers that it needs a relay.
- With several bridges, a relay helps the devices of its own bridge. Pair both with the same one.

[How relays work](design.md#relays) has the details.
