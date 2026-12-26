# Add another bridge

Another bridge is a second connection to Home Assistant, with up to 32 devices of its own. It is for a place with Wi-Fi and many devices, such as a second building. If only a few devices are out of range, [a relay](range.md#relay-or-bridge) is easier.

[Install it](bridges.md) like the first one, on the same MQTT broker. Update the first bridge before that, because version 0.2.0 and older don't answer the new one.

The new bridge sees that the name `bridge` is taken. It calls itself `bridge_` plus the end of its MAC address, and appears in Home Assistant as **ESP-NOW Bridge bridge_…**. You can give each bridge a readable name on the [ESP-NOW page](home-assistant.md). That changes only what Home Assistant shows.

If you build it from YAML, give it a name of your own:

```yaml
esphome:
  name: garage-bridge

espnow2mqtt:
  name: garage
```

A device belongs to the bridge that paired it last. To move one, [pair it again](pairing.md#pair-a-device-again) with the other bridge. Its entities in Home Assistant stay the same.

Each bridge makes its own [backup](design.md#backup) under its name. A board that replaces a dead bridge needs the same name and the same backup key. For a bridge from the browser, press **Replace** on the old bridge on the **ESP-NOW** page, before you pair anything with the new one.
