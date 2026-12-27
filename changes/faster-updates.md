### Changed

- Firmware for devices arrives faster over ESP-NOW, on ESP32 and ESP8266, also through relays. A device asks for up to five packets at once now, and falls back to one if they get lost. Update the bridge first. A device gets its first update after that at the old speed, because its old firmware fetches it. This is not tried on real boards yet ([#380](https://github.com/shakogegia/espnow2mqtt/issues/380)).
