### Changed

- A device can have up to 64 sensors with usual names, and not only about 35. Before, ESPHome refused a device whose names, units and icons took more than 2,048 bytes together. Now they can take 4,096. Such a device needs a bridge with this version or later, so update the bridge first ([#593](https://github.com/shakogegia/espnow2mqtt/issues/593)).
