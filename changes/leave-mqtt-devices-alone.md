### Removed

- The pages of a device and of a bridge on Wi-Fi under **Settings > Devices & services > MQTT** have no link **Visit** to the **ESP-NOW** page any more. Those devices belong to Home Assistant's MQTT integration, and this integration no longer changes them ([#795](https://github.com/shakogegia/espnow2mqtt/issues/795)). A link from an earlier version stays. The page is in the sidebar, as before, and the bridge can bring the link back ([#797](https://github.com/shakogegia/espnow2mqtt/issues/797)).

### Fixed

- A device with a radio, such as a transmitter for 433 MHz, leaves Home Assistant completely when its bridge forgets it. The integration removes only its own entities for that, and Home Assistant's MQTT integration removes the device.
