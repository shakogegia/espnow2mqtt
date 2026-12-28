### Added

- The [config converter](https://shakogegia.github.io/espnow2mqtt/convert) keeps what a device does when the network comes or goes, such as a status light ([#741](https://github.com/shakogegia/espnow2mqtt/issues/741)). The actions under `on_connect` and `on_disconnect` of `wifi`, and under `on_client_connected` and `on_client_disconnected` of `api`, move to `on_connect` and `on_disconnect` of `espnow2mqtt_device`. Before, they were removed with a to-do.

### Changed

- The config converter says what Home Assistant has in place of a `wifi_signal` sensor and a `status` binary sensor ([#741](https://github.com/shakogegia/espnow2mqtt/issues/741)): the sensors "Signal strength", "Packet loss" and "Last seen" that the bridge gives each device.
