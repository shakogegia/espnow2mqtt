### Added

- Cameras that send single pictures, such as of a water meter. Home Assistant shows the last one with its time, and needs this project's integration for it. ESPHome gets them as [`cameras`](https://github.com/shakogegia/espnow2mqtt/blob/main/docs/types.md#cameras) with the action `espnow2mqtt_device.send_picture`, and there is [an example for an ESP32-CAM](https://github.com/shakogegia/espnow2mqtt/blob/main/examples/esphome/camera.yaml). Update the integration, the bridge and any relay before you install such a device ([#159](https://github.com/shakogegia/espnow2mqtt/issues/159)).
