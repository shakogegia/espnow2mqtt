### Added

- Home Assistant can run an [action with several values](https://shakogegia.github.io/espnow2mqtt/types#actions) on a device, such as a text and for how long to show it ([#652](https://github.com/shakogegia/espnow2mqtt/issues/652)). In ESPHome, the `actions` of `api:` move under `espnow2mqtt_device:`. An automation gives the values as JSON over MQTT. The bridge needs this version too.
