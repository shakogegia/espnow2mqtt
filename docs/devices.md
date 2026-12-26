# Make a device

A device is a board with something connected to it, such as a sensor, a button or a lamp. Some people call it a node. It is an ESP32 with Wi-Fi or an [ESP8266](boards.md#esp8266), and it talks to the [bridge](bridges.md) without joining your Wi-Fi.

There are three ways to make one:

| | [Ready-made sensor](sensor.md) | [With ESPHome](esphome.md) | [With Arduino](arduino.md) |
|---|---|---|---|
| Good for | A sensor for temperature, light, motion or a door | Almost anything, without programming | Your own code, and the longest battery life |
| You need | Chrome, Edge or Firefox, to install it from the browser | ESPHome | PlatformIO or the Arduino IDE |
| You write | Nothing | A YAML config | C++ |

Not sure? Take the ready-made sensor if your part is [in its list](sensor.md#connect), and with ESPHome if it isn't. [Examples](examples.md) has configs that you can copy, sorted by what you want to build.

Then [pair the device](pairing.md) with the bridge. You do that once.

## In Home Assistant

Whatever you give the device shows up in Home Assistant by itself. This is a panel with a switch, a number, a list and a button:

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-device-dark.webp">
  <img width="420" src="./images/page-device-light.webp" alt="The values and controls of the panel: LED on, brightness 60, mode comfort, and a restart button.">
</picture>

[Device types](types.md) lists everything that a device can be. One device can be several of these at once.

## Good to know {#rules-for-both}

- **Keys.** An entity is one thing that a device shows in Home Assistant, such as a temperature or a switch. Its key is how Home Assistant recognizes it. In ESPHome it is the entity's `id`, unless you set `key`. An entity without an `id` gets a key from its name, so a new name makes a new entity. With an `id`, a new `name` keeps the entity. A new key makes a new one.
- **Pairing.** A new device looks for a bridge by itself. Also give every device a way to [pair again](pairing.md#pair-a-device-again), such as a button that calls `espnow2mqtt_device.pair` in ESPHome or `device.pair()` in Arduino. The examples use the BOOT or FLASH button.
- **Commands.** After a command, the device reports the state that the entity really has. A sleeping device gets its commands when it next wakes. A command that waits longer than the expiry time, or 1 hour without one, is dropped. For a lock, a garage door, a gate, a siren, a robot or an alarm panel, and for every device that is always on, it is dropped after a minute. Settings, which are entities with the category `config`, wait for as long as it takes.
- **Power loss.** A power loss can drop an event or a command, but never repeats one.
- **Unavailable.** A device that is always on becomes unavailable in Home Assistant when the bridge has heard nothing from it for 5 minutes. One that sleeps needs an expiry time for that. Without one it stays available, because a door contact can be silent for months. A button keeps showing its last press.
- **Expiry.** With an expiry time, a device that sleeps and its sensors become unavailable when reports stop. Set it to at least two or three times the report interval. A device that is always on repeats the state of a binary sensor and a text sensor by itself, because those often stay the same for days. It doesn't repeat a number, so a broken sensor still shows up.
