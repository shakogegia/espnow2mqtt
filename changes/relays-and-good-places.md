### Changed

- **Find a good place** says more behind a relay with an ESP8266, which can't measure the signal. In place of "Not available", it now goes by the checks that got an answer: Good, Fair or Weak, with a bar for each one, and the sound goes by them too. "Last answers: 9 of 10" is now "Answered: 9 of the last 10 checks" ([#809](https://github.com/shakogegia/espnow2mqtt/issues/809)).

### Fixed

- An ESP8266 that is a relay is always in the list of connections, in **Find a good place** and in the settings of a device. Before, the bridge knew it only after a device had used it, and forgot it when it restarted. Home Assistant now remembers relays by itself. With this version, a relay also says that it is one, so a new one is there right away ([#809](https://github.com/shakogegia/espnow2mqtt/issues/809)).
