### Fixed

- A device's page says **Changed in ESPHome** also after an edit that removes something from the YAML, such as the battery. ESPHome then deletes the last build, and the page needed that to recognize the device ([#484](https://github.com/shakogegia/espnow2mqtt/issues/484)).
- If Home Assistant can't ask ESPHome what has changed, the device's page says so, and why ([#484](https://github.com/shakogegia/espnow2mqtt/issues/484)).
