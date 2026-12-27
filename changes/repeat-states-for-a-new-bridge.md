### Fixed

- A device that is always on reports all its states at once after you forget it and pair it again, and after the bridge has started again. Before, a lamp could stay unknown in Home Assistant until somebody switched it. The devices need the new version for this, the bridge doesn't ([#525](https://github.com/shakogegia/espnow2mqtt/issues/525)).
