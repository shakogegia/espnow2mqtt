### Added

- An automation can flash a light of an ESPHome device with `flash: short` or `flash: long`, and the light then goes back to what it did before ([#610](https://github.com/shakogegia/espnow2mqtt/issues/610)). It needs `flash_lights: true` on the device. **Update the bridge before the device**, because a bridge before 0.32.0 refuses such a device. [Read more](https://shakogegia.github.io/espnow2mqtt/types#flash).
