### Added

- A device sends the warnings and errors of its log, such as a sensor that doesn't answer, and the ESP-NOW page lists them in the activity. ESPHome devices do it by themselves, and `send_warnings: false` turns it off. An Arduino sketch calls `device.warn()` or `device.error()`. Update the integration, the bridge and the device for this ([#539](https://github.com/shakogegia/espnow2mqtt/issues/539)).
