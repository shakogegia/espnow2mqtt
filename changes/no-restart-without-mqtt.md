### Fixed

- A bridge with [direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) no longer restarts every 15 minutes while the MQTT server is off. That interrupted direct control for a moment, and Home Assistant never heard of what had changed meanwhile ([#519](https://github.com/shakogegia/espnow2mqtt/issues/519)).
