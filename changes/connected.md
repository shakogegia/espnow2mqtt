### Added

- A device can notice that the bridge doesn't answer. In ESPHome, there are `on_connect`, `on_disconnect` and the condition `espnow2mqtt_device.connected`, and a status LED blinks. In Arduino, there is `device.connected()` ([#408](https://github.com/shakogegia/espnow2mqtt/issues/408)).
- The page that converts an ESPHome config changes `api.connected` and `wifi.connected` to that condition ([#408](https://github.com/shakogegia/espnow2mqtt/issues/408)).
