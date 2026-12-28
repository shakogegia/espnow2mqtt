### Added

- `espnow2mqtt_device.call` and `espnow2mqtt_device.event` take [`data_template` and `variables`](https://shakogegia.github.io/espnow2mqtt/device-actions#templates), as `homeassistant.action` does on Wi-Fi ([#717](https://github.com/shakogegia/espnow2mqtt/issues/717)). Home Assistant fills the templates in with the variables of the device. A template can't read states. This needs the integration, and any bridge can do it.
- The [page that converts a config](https://shakogegia.github.io/espnow2mqtt/convert) keeps `data_template` and `variables`. Before, it left such an action to you.
