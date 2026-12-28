### Added

- A device can [fire an event in Home Assistant](https://shakogegia.github.io/espnow2mqtt/device-actions#fire-an-event) with `espnow2mqtt_device.event`, as `homeassistant.event` does on Wi-Fi ([#712](https://github.com/shakogegia/espnow2mqtt/issues/712)). So the automations that start from such an event stay as they are. Home Assistant asks first if the device may do it. This needs the integration, and any bridge can do it.
- The [page that converts a config](https://shakogegia.github.io/espnow2mqtt/convert) changes `homeassistant.event` by itself.
