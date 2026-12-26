# Extend the range with relays

A device that is too far from the bridge can reach it through another device. That one is a **relay**: it does its own work, such as a smart plug halfway, and also passes on what the far device sends.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/relay-dark.svg">
  <img src="./images/relay-light.svg" alt="A device that is too far for the bridge sends to a relay, and the relay passes it on to the bridge.">
</picture>

Devices find a relay by themselves, and there are no routes to set up. A device uses one only when the bridge doesn't answer.

## A relay or another bridge? {#relay-or-bridge}

They are different things. A relay is one of your normal devices that also helps others. [Another bridge](another-bridge.md) is a second connection to Home Assistant, with devices of its own.

| | A relay | Another bridge |
|---|---|---|
| Take it if | A few devices are out of range, such as in the garden | A place with Wi-Fi has many devices, such as a second building, or you have more than 32 |
| It needs | Mains power, no Wi-Fi | Wi-Fi, or a USB cable to the Home Assistant computer |
| Devices belong to | The bridge that you have | The new bridge |
| Room for more devices | No, it counts as one of the 32 | 32 more |

**Not sure? Take a relay.** But first look at the signal on the **ESP-NOW** page, because sometimes it is enough to move the bridge.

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
- Without any relay in range, the devices behind it can't reach the bridge.

[How relays work](design.md#relays) has the details.
