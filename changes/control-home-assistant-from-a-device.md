### Added

- A switch, a number, a select, a button or a text in ESPHome can control an entity in Home Assistant: give it `platform: espnow2mqtt_device` and an `entity_id`, as with `platform: homeassistant` on Wi-Fi. It shows the state that Home Assistant has, and runs an action when you change it. [Control an entity](https://shakogegia.github.io/espnow2mqtt/device-actions#control-an-entity) has examples.

### Changed

- [Convert an existing config](https://shakogegia.github.io/espnow2mqtt/convert) keeps a switch, a number, a select, a button or a text that controlled Home Assistant, and only changes its platform. Before, it removed them.
