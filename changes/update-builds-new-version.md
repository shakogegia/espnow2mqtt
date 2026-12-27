### Fixed

- **Update** and **Update them** let ESPHome get the newest code of espnow2mqtt first. ESPHome keeps its copy for a day, so an update soon after a release could install the same version again. If a config can't get a newer version, such as one with `@v0.20.0`, nothing is installed and the page says which line to change ([#436](https://github.com/shakogegia/espnow2mqtt/issues/436)).
- **Recent activity** says that a download took "41 seconds" instead of "0:41 minutes" ([#437](https://github.com/shakogegia/espnow2mqtt/issues/437)).
