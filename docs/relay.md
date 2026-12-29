# Use a relay

A device that is too far from the bridge can reach it through another device. That one is a **relay**: it does its own work, such as a smart plug halfway, and also passes on what the far device sends.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/relay-dark.svg">
  <img src="./images/relay-light.svg" alt="A device that is too far for the bridge sends to a relay, and the relay passes it on to the bridge.">
</picture>

Devices find a relay by themselves, and there are no routes to set up. A device uses one only when the bridge doesn't hear it well. For a place with many devices, [another bridge](range.md#relay-or-bridge) is better.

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

In ESPHome, `relay_switch: extend_range` instead of `relay: true` lets a switch of the device decide. When it changes, the device restarts.

### Without ESPHome, from the browser {#browser}

A spare ESP32 or ESP8266 and a USB charger are enough, with nothing connected to the board:

1. [Install the ready sensor](sensor.md#install) on it, and [pair it](sensor.md#pair) next to the bridge.
2. On its page in Home Assistant, turn on **Relay**. The board restarts, and from then on passes on what other devices send.
3. Pair the far device next to the bridge, if you haven't yet, and put both in their places.

If you connect a sensor to the board, it measures as well. Leave **Save battery** off, because a relay must always be on.

### See if it works {#check}

**Connected through** on the far device's page now shows the relay's name instead of `Bridge`. **Signal strength** is then that of the relay.

On the **ESP-NOW** page, **Connections** shows the way of each device's latest packet, and how well the relay hears the device. So you can see if the far device is in a good place. For this, the bridge and the relay need version 0.14.0 or later. The far device needs no new firmware. The number can take a few reports to appear, and an ESP8266 as the relay can't measure it. Then the device's page says **Not available** (**Not measured** up to version 0.47.1).

A relay is a device too, and its own packets can take another way than those that it passes on. So it can be under **Through** itself. That isn't a chain.

If a device needs two relays in a row, the page names both, such as "via Kitchen plug, then Hall plug". This needs version 0.21.0 on the bridge and on the last relay. If the last relay hasn't said the name of the first one yet, or is older, the page says "2 relays". The signal is then how well the first of them hears the device.

## Is it a mesh? {#mesh}

It does what most people want from a mesh, but it is simpler:

| | With relays here |
|---|---|
| Devices find their way by themselves | Yes |
| Commands and [updates](updates.md) work through a relay | Yes, but updates can take longer |
| If a relay is off, another one in range takes over | Yes |
| A relay can read what it passes on | No, each device has its own key |
| Relays in a row | Two at most. To go farther, [add another bridge](another-bridge.md) |
| Every device passes on packets | No, only the ones where you turn it on. Devices on a battery can't |
| Devices talk to each other | No, only with the bridge |

## When a device uses the relay {#when}

A device looks for the best way by itself, packet by packet:

- **It starts with the bridge.** Only when no answer comes does it send to everyone nearby, and then a relay can help.
- **After an answer through a relay, it sends to everyone first.** So the bridge and the relay can both hear it, and the bridge uses the copy that arrives first. Only when eight answers in a row came directly from the bridge does the device send to the bridge alone again.
- **An ESP8266 always sends to everyone,** so for each packet the bridge takes what arrives first.

So a device with a weak signal prefers a good relay by itself, and you don't have to set anything. If you want to, you can [choose the way yourself](#choose). It uses both ways at the same time, and the page can show either one. That is good, because fewer packets get lost.

For this, the device itself needs version 0.24.0 or later. An older one goes back to the bridge after a single direct answer, so it changes more often and loses more packets.

The **ESP-NOW** page shows the way of one recent packet of each device, about once a minute. If one device shows "via" a second one, and that one "via" a third, these were different packets, and not a chain.

A weak signal alone is no problem, even with a good relay right next to the device. As long as almost nothing gets lost, the direct way is the faster one, because a relay sends each packet and each answer again. [Updates](updates.md) also take a little longer through a relay, and much longer if the bridge, the relay or the device has version 0.26.0 or older, or if the relay is an ESP8266. So the bridge begins each one on the direct way, and moves to a relay only if too much gets lost there. Look at the packet loss on the **ESP-NOW** page: if it is low, leave the device where it is. If it is high, move the device a little. Closer to the bridge, it gets a better signal. Farther away, where the bridge doesn't reach it any more, it stays with the relay.

### Choose the way yourself {#choose}

**Automatic** is right for almost every device. But if a device changes between two ways and you want it to stay with one, choose it:

1. Open the device on the **ESP-NOW** page, select **Settings**, and then **Change** next to **Connection**. It is there when the bridge has a relay. An ESP8266 with version 0.48.0 or older is in the list only after it has passed something on. Before version 0.40.0, the button **Change connection** is on the card of the device.
2. Choose **Straight to the bridge**, or the relay.

The device keeps to that from its next reports on. The bridge needs version 0.35.0 or later. The device and the relay need no new firmware.

To compare the ways before you choose, open **Find a good place** on the same page, and [try them there](range.md#place).

If the way doesn't work, such as when the relay is off, nothing gets lost: the device uses another way, and the **ESP-NOW** page says so. The bridge tries your choice again after 10 minutes, and later once an hour. An [update](updates.md) always takes the best way.

With two relays in a row, you choose the one that is next to the bridge.

### When the relay is off {#off}

It depends on where the device is:

- **In range of the bridge or of another relay,** it uses that by itself, also if the relay went off while the device slept.
- **Out of range of both,** it tries again later. Its newest values arrive when the relay is back. An event, such as a press of a button, is lost, because a late one could switch something when nobody expects it.

## Good to know

- The far device needs no new firmware. With version 0.4.0 or later it is awake for a shorter time, because it remembers that it needs a relay.
- With several bridges, a relay helps the devices of its own bridge. Pair both with the same one.

[How relays work](design.md#relays) has the details.
