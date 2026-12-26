### Changed

- A bridge on Wi-Fi listens to all controls of a device with one MQTT subscription, instead of one for each. It needs less memory, and no control is left out when many devices have many controls ([#383](https://github.com/shakogegia/espnow2mqtt/issues/383)).
