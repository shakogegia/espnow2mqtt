### Added

- There is a [ready sensor](https://shakogegia.github.io/espnow2mqtt/sensor) to install from the browser. Connect a sensor for temperature, humidity, pressure or light, or a door contact. The firmware finds out by itself what is there, and Home Assistant shows only that. For a battery, turn on **Save battery** in Home Assistant ([#242](https://github.com/shakogegia/espnow2mqtt/issues/242)).
- Your own ESPHome devices can do the same: `optional: true` hides an entity until it has a value, and `sleep_switch` lets a switch decide if the device sleeps.
