### Changed

- Updates get through a weak signal faster. In a simulation of a very weak signal, an update through a relay takes 1 min 8 s instead of 2 min 4 s, and one without a relay 1 min 6 s instead of 1 min 25 s. A device with a weak signal also finds out sooner that a relay near it is the better way ([#551](https://github.com/shakogegia/espnow2mqtt/issues/551)). Update the bridge first, then the relays, and then the devices.

### Fixed

- An update no longer takes many minutes if two relays are near the device, and the first one hears it only now and then ([#551](https://github.com/shakogegia/espnow2mqtt/issues/551)).
- The recent activity says that packets got lost "more than 1000 times" when the device has stopped counting. Before, it said "1023 times" ([#551](https://github.com/shakogegia/espnow2mqtt/issues/551)).
