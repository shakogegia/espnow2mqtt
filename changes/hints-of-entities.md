### Added

- Settings of ESPHome's entities that got lost before now work in Home Assistant ([#587](https://github.com/shakogegia/espnow2mqtt/issues/587)): `mode: password` of a text, `mode: box` and `mode: slider` of a number, `assumed_state` of a switch, and `disabled_by_default` of every entity. **If a device uses one of them, update the bridge before the device**, because a bridge before 0.31.0 refuses such a device. Arduino has `hints` for them. [Read more](https://shakogegia.github.io/espnow2mqtt/types#hints).
