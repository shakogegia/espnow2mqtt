### Added

- **Create it in ESPHome** on the ESP-NOW page can start from an example, such as a door contact, a button or a light ([#423](https://github.com/shakogegia/espnow2mqtt/issues/423)). ESPHome then gets the whole config with your name, your chip and the key for updates, and its first lines say what to connect where.

### Fixed

- The [ESPHome examples](https://shakogegia.github.io/espnow2mqtt/examples) no longer use pins that the flash of an ESP32-C5 or the USB port of an ESP32-C3 needs ([#423](https://github.com/shakogegia/espnow2mqtt/issues/423)). An ESP32 keeps its pins, except that the second pin of a sensor is now GPIO5 instead of GPIO18.
