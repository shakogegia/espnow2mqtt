# Add another bridge

Another bridge is a second connection to Home Assistant, with up to 64 devices of its own. It is for a place with Wi-Fi and many devices, such as a second building, or for [many devices with a lot of sensors](boards.md#limits-of-one-bridge). If only a few devices are out of range, [a relay](range.md#relay-or-bridge) is easier.

[Install it](bridges.md) like the first one, on the same MQTT broker. The buttons **Add a Wi-Fi bridge** and **Add a USB bridge** under **Settings > Devices & services > ESP-NOW** help with it.

The new bridge sees that the name `bridge` is taken. It calls itself `bridge_` plus the end of its MAC address, and appears in Home Assistant as **ESP-NOW Bridge bridge_…**. You can give each bridge a readable name on the [ESP-NOW page](home-assistant.md). That changes only what Home Assistant shows.

If you build it from YAML, give it a name of your own:

```yaml
esphome:
  name: garage-bridge

espnow2mqtt:
  name: garage
```

A device belongs to the bridge that paired it, until you move it.

## Move a device to another bridge {#move}

You don't have to pair it again, and nobody has to walk to it. Its entities, its history and what it may do in Home Assistant stay.

1. On the **ESP-NOW** page, open the device and select **Settings**.
2. Next to **Bridge**, select **Move**.
3. Choose the new bridge and select **Move**. It takes a few seconds, and the page says when the new bridge hears the device.

A device that sleeps uses the new bridge after it next wakes. If a device doesn't reach the new bridge, it goes back to the old one by itself, and **Recent activity** says so. Put it closer to the new bridge or [add a relay](relay.md) there, and then move it again.

- Both bridges have to be online, with a version after 0.42.0. The device can have an older one, from version 0.6.0 on.
- [Direct control](direct-control.md) needs both devices on the same bridge. Its rows wait while only one of them has moved, and go on when the other one follows.
- If the device is [a relay](relay.md), the devices behind it stay with their bridge and look for another way. You can move them too.
- If you chose [how the device connects](relay.md#choose), it is **Automatic** on the new bridge.

Without the integration, or if the page can't move it, [pair the device again](pairing.md#pair-a-device-again) with the other bridge. Its entities stay the same then too.

## Backups

Each bridge makes its own backup. [Replace the bridge](backup.md#replace-a-broken-bridge) says how a new board takes over from one of them.
