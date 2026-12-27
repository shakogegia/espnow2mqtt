### Added

- A sensor, a binary sensor or a text sensor in ESPHome can have the state of an entity in Home Assistant: give it `platform: espnow2mqtt_device` and an `entity_id`, as with `platform: homeassistant` on Wi-Fi. A display then uses it like any other sensor, without `watch` and a lambda. [Read a state](https://shakogegia.github.io/espnow2mqtt/device-actions#read-a-state) has an example.

### Changed

- [Convert an existing config](https://shakogegia.github.io/espnow2mqtt/convert) only changes the platform of a sensor that read Home Assistant. It no longer makes a template and a `watch` of it.
- ESPHome refuses a device that reads more states of Home Assistant than fit into one packet. Before, the device said so in its log and read none of them.
