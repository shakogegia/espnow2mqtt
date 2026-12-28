### Changed

- A config with more than 64 entities now says what to do ([#730](https://github.com/shakogegia/espnow2mqtt/issues/730)). The [config converter](https://shakogegia.github.io/espnow2mqtt/convert) counts them and says how many to leave out, and the message of ESPHome gives the same advice.

### Fixed

- The config converter lets what used a second clock use the first one ([#730](https://github.com/shakogegia/espnow2mqtt/issues/730)). Before, a display with `id(sntp_time).now()` was left with a to-do when the config also had a `homeassistant` clock. The first clock also takes the time zone of the second if it has none.
- The config converter refuses a config with `libretuya`, the older name of the LibreTiny chips, which have no ESP-NOW ([#730](https://github.com/shakogegia/espnow2mqtt/issues/730)).
