### Added

- A device on an ESP32 now lowers its transmit power by itself if the bridge doesn't hear it at full power. Some [small boards](https://shakogegia.github.io/espnow2mqtt/boards#small-boards) need that. Boards with a good radio keep their range ([#265](https://github.com/shakogegia/espnow2mqtt/issues/265)).
- The **LED** switch of the test device for ESP32 chips now turns on the LED of common boards. Before, it was **Test switch** and only showed up in the log ([#265](https://github.com/shakogegia/espnow2mqtt/issues/265)).

### Fixed

- The bridge no longer refuses a device that is close but has to send with low power ([#265](https://github.com/shakogegia/espnow2mqtt/issues/265)).
- A device on a battery that had lost its bridge no longer stops in the middle of pairing with another one ([#265](https://github.com/shakogegia/espnow2mqtt/issues/265)).
