### Fixed

- A bridge on USB is found again when its port gets another name, such as `/dev/ttyACM1` instead of `/dev/ttyACM0` after a restart of the computer. This works for boards whose chip has USB built in, such as an ESP32-S3, C3 or C6. Before, you had to select **Change the port**. ([guide](https://shakogegia.github.io/espnow2mqtt/troubleshooting#usb-bridge))
