### Fixed

- ESPHome now says before the install if a device has more entities than a bridge can keep. Before, such a device was installed and then didn't start. About 35 sensors fit ([#592](https://github.com/shakogegia/espnow2mqtt/issues/592)).
- A device with a `select` or an `event` starts even if one of its options is longer than 63 bytes. Home Assistant shows the first 63 bytes of it ([#592](https://github.com/shakogegia/espnow2mqtt/issues/592)).
