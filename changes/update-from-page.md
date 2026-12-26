### Added

- The **ESP-NOW** page [installs new firmware on a device](https://shakogegia.github.io/espnow2mqtt/updates) from a file that you drop on it. Home Assistant can make and keep the key that signs it, so you need no command line. It needs an ESP32 with `updates` in its firmware. A device that already takes updates needs no USB for this: give Home Assistant the key that you have. The bridge needs this version ([#181](https://github.com/shakogegia/espnow2mqtt/issues/181)).
- In ESPHome, `updates` needs only the `public_key`. The product is then the name of the device, and the build is the time.

### Fixed

- `tools/ota.py` can check and remove a firmware of more than 2 MB on Mosquitto. Mosquitto holds back only 1000 messages for one reader, and dropped the rest.
