### Fixed

- [Direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) works reliably while Home Assistant or the MQTT broker is away. Before, most presses did nothing if one of the devices also measures something. With a bridge on a USB cable, that happened during every restart of Home Assistant ([#325](https://github.com/shakogegia/espnow2mqtt/issues/325)).
- Devices and relays stay on the bridge's channel while Home Assistant or the MQTT broker is away. Before, most of them searched all channels for the bridge again and again ([#325](https://github.com/shakogegia/espnow2mqtt/issues/325)).
