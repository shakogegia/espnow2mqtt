### Added

- A device that is always on reports all its states again once an hour. If your MQTT broker loses them, such as a Mosquitto without `persistence true` when it restarts, a lamp no longer stays unknown in Home Assistant until somebody switches it. The devices need the new version for this, the bridge doesn't ([#521](https://github.com/shakogegia/espnow2mqtt/issues/521)).
