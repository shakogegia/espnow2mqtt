### Added

- The page of a device that is always on shows its log as it is written, without a cable. `live_log: true` in the YAML of an ESPHome device, or `.live_log = true` in an Arduino sketch, gives the device the switch **Live log**. While it is on, the device sends every line, and it turns itself off after 10 minutes. Update the integration, the bridge and the device for this ([#539](https://github.com/shakogegia/espnow2mqtt/issues/539)).
