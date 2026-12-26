### Added

- ESPHome warns, and an Arduino device says in its log, if values expire before a sleeping device reports again. Set `expire_after` to at least two or three times the sleep ([#212](https://github.com/shakogegia/espnow2mqtt/issues/212)).
- An example for a [button on a battery](https://github.com/shakogegia/espnow2mqtt/blob/main/examples/esphome/button.yaml) in ESPHome ([#217](https://github.com/shakogegia/espnow2mqtt/issues/217)).
- ESPHome warns about an analog sensor on a pin that the chip can't measure while its radio is on. The page about boards [lists the pins that work](https://shakogegia.github.io/espnow2mqtt/boards#pins) ([#217](https://github.com/shakogegia/espnow2mqtt/issues/217)).
