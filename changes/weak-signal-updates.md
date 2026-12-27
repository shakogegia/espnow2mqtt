### Changed

- Updates get through a weak signal faster. In a simulation of a very weak signal, an update through a relay takes 1 min 8 s instead of 2 min 4 s, and one without a relay 1 min 6 s instead of 1 min 25 s. A device with a weak signal also finds out sooner that a relay near it is the better way ([#551](https://github.com/shakogegia/espnow2mqtt/issues/551)). Update the bridge first. For the full effect, the device has to run this version already before the update.
