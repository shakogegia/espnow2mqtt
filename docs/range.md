# Extend the range

If a device is too far from the bridge, you can put a relay between them or add another bridge.

| | A relay | Another bridge |
|---|---|---|
| What it is | One of your devices, on mains power | One more ESP32 |
| Needs Wi-Fi where it stands | No | Yes |
| Good for | A few devices that are out of range | A place with many devices, or more than 32 in all |

First look at the signal on the **ESP-NOW** page. Sometimes it is enough to move the bridge.

## Use a relay

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/relay-dark.svg">
  <img src="./images/relay-light.svg" alt="A device that is too far for the bridge sends to a relay, and the relay passes it on to the bridge.">
</picture>

Any device on mains power can be a relay besides its own work, for example a smart plug halfway. Relays have run only in simulations so far.

| ESPHome | Arduino |
|---|---|
| `relay: true` under `espnow2mqtt_device` | `.stays_awake = true, .relay = true` in the options |

1. Turn the option on in a device that never sleeps, and flash it.
2. Pair the relay and the far device next to the bridge. Pairing doesn't work through a relay.
3. Put the relay where it still reaches the bridge, and the far device where it reaches the relay.

There is nothing to choose: a device uses a relay only when the bridge doesn't answer, and any relay in range that is paired with the same bridge will do. **Connected through** on the device's page shows the relay's name, or `Bridge`. **Signal strength** is then that of the relay.

- The far device needs no new firmware. With version 0.4.0 or later it is awake for a shorter time, because it remembers that it needs a relay.
- Up to two relays in a row work.
- With several bridges, a relay helps the devices of its own bridge. Pair both with the same one.
- Commands, states and [updates](updates.md) work through a relay too, but updates take longer.
- Without the relay, the devices behind it can't reach the bridge. [Another bridge](#add-another-bridge) is the better choice for a place with Wi-Fi and many devices.

## Add another bridge

[Install it](flash.md) like the first one, on the same MQTT broker. Update the first bridge before that, because version 0.2.0 and older don't answer the new one.

The new bridge sees that the name `bridge` is taken. It calls itself `bridge_` plus the end of its MAC address, and appears in Home Assistant as **ESP-NOW Bridge bridge_…**. You can give each bridge a readable name on the [ESP-NOW page](home-assistant.md). That changes only what Home Assistant shows.

If you build it from YAML, give it a name of your own:

```yaml
esphome:
  name: garage-bridge

espnow2mqtt:
  name: garage
```

A device belongs to the bridge that paired it last. To move one, [pair it again](pairing.md#pair-a-device-again) with the other bridge. Its entities in Home Assistant stay the same.

Each bridge makes its own [backup](design.md#backup) under its name. A board that replaces a dead bridge needs the same name and the same backup key. For a bridge from the browser with a name other than `bridge`, run the ESPHome action `set_name` in Home Assistant on the new board, before you pair anything with it.
