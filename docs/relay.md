# Use a relay

A device that is too far from the bridge can reach it through another device. That one is a **relay**: it does its own work, such as a smart plug halfway, and also passes on what the far device sends.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/relay-dark.svg">
  <img src="./images/relay-light.svg" alt="A device that is too far for the bridge sends to a relay, and the relay passes it on to the bridge.">
</picture>

Devices find a relay by themselves, and there are no routes to set up. A device uses one only when the bridge doesn't answer. For a place with many devices, [another bridge](range.md#relay-or-bridge) is better.

## Set it up

Any device that is always on mains power can be one.

### From the browser {#browser}

A spare ESP32 or ESP8266 and a USB charger are enough, with nothing connected to the board:

1. [Install the ready sensor](sensor.md#install) on it, and [pair it](sensor.md#pair) next to the bridge.
2. On its page in Home Assistant, turn on **Relay**. The board restarts, and passes on what other devices send.
3. Pair the far device next to the bridge too, if you haven't yet. Pairing doesn't work through a relay.
4. Put the relay where it still reaches the bridge, and the far device where it reaches the relay.

If you connect a sensor to the board, it measures as well. A relay must always be on, so leave **Save battery** off.

### With your own firmware {#own}

You turn it on with one option:

| ESPHome | Arduino |
|---|---|
| `relay: true` under `espnow2mqtt_device` | `.stays_awake = true, .relay = true` in the options |

1. Add the option to a device that never sleeps, and flash it.
2. Pair the relay and the far device next to the bridge. Pairing doesn't work through a relay.
3. Put both in their places, as above.

In ESPHome, `relay_switch: extend_range` instead of `relay: true` lets a switch of the device decide. When it changes, the device restarts.

### See if it works {#check}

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
| Relays in a row | Two at most |
| Every device passes on packets | No, only the ones where you turn it on. Devices on a battery can't |
| Devices talk to each other | No, only with the bridge |

## Good to know

- The far device needs no new firmware. With version 0.4.0 or later it is awake for a shorter time, because it remembers that it needs a relay.
- With several bridges, a relay helps the devices of its own bridge. Pair both with the same one.
- Without any relay in range, the devices behind it can't reach the bridge.

[How relays work](design.md#relays) has the details.
