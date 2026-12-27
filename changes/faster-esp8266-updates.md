### Changed

- The recent activity says where the time of a download went: how long the device's flash took, and how often packets got lost ([#439](https://github.com/shakogegia/espnow2mqtt/issues/439)).

### Fixed

- An ESP8266 no longer takes the time that its flash needs for lost packets, which made it ask for fewer packets at a time ([#439](https://github.com/shakogegia/espnow2mqtt/issues/439)).
