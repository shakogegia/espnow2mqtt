### Fixed

- An ESP8266 no longer forgets its bridge if the power fails while it saves. With ESPHome that could happen at any start or command, and in a sketch about once in 90 of them. The device now keeps two copies of its pairing, and with ESPHome it no longer erases its flash for every command. If you go back to an older version on an ESP8266 with ESPHome, pair it again ([#547](https://github.com/shakogegia/espnow2mqtt/issues/547)).
