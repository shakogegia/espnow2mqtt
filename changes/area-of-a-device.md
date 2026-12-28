### Added

- The `area` under `esphome:` puts a new device into that area of Home Assistant, as on Wi-Fi ([#723](https://github.com/shakogegia/espnow2mqtt/issues/723)). In Arduino it is `.area` next to `.name`. This needs a bridge with version 0.37.0 or newer. One from 0.32.0 on leaves the area out, and an older one refuses the device, so update the bridge first.
