### Changed

- Updates of an ESP32 take less time again ([#483](https://github.com/shakogegia/espnow2mqtt/issues/483)). A bridge on a USB cable reads the firmware from it much faster, so it no longer holds up the packets to the device. The encryption of long packets takes a fifth of the time, and a device asks for the next part before it writes the last one to its flash.
- The bridge sends a packet of a firmware again by itself if the device's radio didn't get it. Before, the device had to notice that.

### Fixed

- Updates of a device with a weak signal and a relay near it took many minutes, or failed with "The device lost the connection 3 times" ([#483](https://github.com/shakogegia/espnow2mqtt/issues/483)). The bridge kept going back to the direct way. Now it begins there, moves to the relay if too much gets lost, and stays there. This needs only a new bridge.
- A relay near an ESP8266 made its updates slower, because the bridge answered each request a second time through the relay ([#483](https://github.com/shakogegia/espnow2mqtt/issues/483)). This needs only a new bridge, too.
