### Fixed

- **Connections** on the ESP-NOW page sorts the devices by the way of their latest packet: straight to the bridge, or through which relay. Before, it drew a chain of relays when a relay's own packets went through another one, although no packet took that way ([#527](https://github.com/shakogegia/espnow2mqtt/issues/527)).
