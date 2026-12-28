### Changed

- The [page that converts a config](https://shakogegia.github.io/espnow2mqtt/convert) writes a `homeassistant.action` for several entities as one `espnow2mqtt_device.call` for each of them ([#715](https://github.com/shakogegia/espnow2mqtt/issues/715)). Before, it left that to you.
