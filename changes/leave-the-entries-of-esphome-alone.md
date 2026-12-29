### Changed

- **Home Assistant no longer removes anything from ESPHome's integration** ([#795](https://github.com/shakogegia/espnow2mqtt/issues/795)). You delete it there yourself, under **Settings > Devices & services > ESPHome**:
  - **Replace the old one**, for a device that was on Wi-Fi before, now asks you to delete the old device under ESPHome. The new one takes over its entity IDs, names and settings [as soon as it is gone](https://shakogegia.github.io/espnow2mqtt/esphome#replace).
  - After a bridge [changed from Wi-Fi to USB](https://shakogegia.github.io/espnow2mqtt/switch-connection#wifi-to-usb), a message under **Settings > Repairs** asks you to delete it from ESPHome. Before, Home Assistant did this, or the message had a button for it.
  - If a bridge can't change from USB to Wi-Fi, what ESPHome got for it stays there for your next try.
