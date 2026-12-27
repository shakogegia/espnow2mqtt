### Fixed

- A new bridge on a USB cable finds out by itself if its board can only be heard at low power, as some small boards with an ESP32-C3 do. Before, no device could pair with such a bridge ([#530](https://github.com/shakogegia/espnow2mqtt/issues/530)).
