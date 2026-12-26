### Added

- An ESP8266 can take new firmware over ESP-NOW, too. This is off, and **[read about the risk](https://shakogegia.github.io/espnow2mqtt/updates#esp8266) before you turn it on**: it can't go back to its old firmware, so a bad update leaves it dead until you connect it over USB. Update the bridge and the integration first ([#180](https://github.com/shakogegia/espnow2mqtt/issues/180)).
