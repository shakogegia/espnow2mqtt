### Fixed

- ESPHome uses its copy of `main` for a day, so a new install could still get old code. An ESP8266 restarted all the time again that way, with a mistake that was fixed long before. The bridge's YAML and all examples now have `refresh: 0s`. In a config that you have, add it below `source:` under `external_components`.
- An ESPHome build with PlatformIO kept the old device library after an update, until you cleaned the build files.
