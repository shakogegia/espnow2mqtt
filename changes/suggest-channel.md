### Added

- The ESP-NOW page suggests a Wi-Fi channel for a bridge on a USB cable, and says why. The bridge listens for the Wi-Fi networks around it, and the page also looks at how well your devices get through. Click the pencil on the bridge's card, then **Change** next to **Wi-Fi channel**. The bridge needs this version first ([how](https://shakogegia.github.io/espnow2mqtt/bridge#its-wi-fi-channel), [#351](https://github.com/shakogegia/espnow2mqtt/issues/351)).
- A new bridge on a USB cable takes the quietest of the channels 1, 6 and 11 by itself, instead of always 1. A bridge that has devices stays on its channel. In your own ESPHome config, add `choose_channel: true` under `espnow2mqtt:` for this ([#351](https://github.com/shakogegia/espnow2mqtt/issues/351)).

### Fixed

- If packets get lost at a good signal, the page of a device on a USB bridge suggests to change the channel of the bridge, not of the router ([#351](https://github.com/shakogegia/espnow2mqtt/issues/351)).
