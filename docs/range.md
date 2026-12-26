# Extend the range with relays

A device that is too far from the bridge can reach it through another device. That one is a **relay**: it does its own work, such as a smart plug halfway, and also passes on what the far device sends.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/relay-dark.svg">
  <img src="./images/relay-light.svg" alt="A device that is too far for the bridge sends to a relay, and the relay passes it on to the bridge.">
</picture>

Devices find a relay by themselves, and there are no routes to set up. A device uses one only when the bridge doesn't answer.

First look at the signal on the **ESP-NOW** page. Sometimes it is enough to move the bridge.

## Use a relay

Any device that is always on mains power can be one. You turn it on with one option:

| ESPHome | Arduino |
|---|---|
| `relay: true` under `espnow2mqtt_device` | `.stays_awake = true, .relay = true` in the options |

1. Add the option to a device that never sleeps, and flash it.
2. Pair the relay and the far device next to the bridge. Pairing doesn't work through a relay.
3. Put the relay where it still reaches the bridge, and the far device where it reaches the relay.

**Connected through** on the far device's page now shows the relay's name instead of `Bridge`. **Signal strength** is then that of the relay. On the **ESP-NOW** page, **Connections** shows which device goes through which relay.

## Is it a mesh? {#mesh}

It does what most people want from a mesh, but it is simpler:

| | With relays here |
|---|---|
| Devices find their way by themselves | Yes |
| Commands and [updates](updates.md) work through a relay | Yes, but updates take longer |
| If a relay is off, another one in range takes over | Yes |
| A relay can read what it passes on | No, each device has its own key |
| Relays in a row | Two at most |
| Every device passes on packets | No, only the ones where you turn it on. Devices on a battery can't |
| Devices talk to each other | No, only with the bridge |

## Good to know

- The far device needs no new firmware. With version 0.4.0 or later it is awake for a shorter time, because it remembers that it needs a relay.
- With several bridges, a relay helps the devices of its own bridge. Pair both with the same one.
- A relay counts as one of the 32 devices of its bridge.
- Without any relay in range, the devices behind it can't reach the bridge.

## A relay or another bridge? {#relay-or-bridge}

| | A relay | [Another bridge](another-bridge.md) |
|---|---|---|
| What it is | One of your devices, on mains power | One more ESP32 |
| Needs Wi-Fi where it stands | No | Yes, or a USB cable to the Home Assistant computer |
| Good for | A few devices that are out of range | A place with many devices, or more than 32 in all |

[How relays work](design.md#relays) has the details.
