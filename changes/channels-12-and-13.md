### Added

- For a bridge on a USB or a network cable, you can choose the Wi-Fi channels 12 and 13 yourself, in countries that allow them. It goes by the country that is set in Home Assistant, and the page says why they are missing where they are. A bridge never takes them by itself. [More about them](https://shakogegia.github.io/espnow2mqtt/bridge#channels-12-and-13). Update the integration and the bridge for this ([#814](https://github.com/shakogegia/espnow2mqtt/issues/814)).

### Fixed

- A bridge that changes from Wi-Fi to a cable stays on the channel of your router also if that is 12 or 13. Before, it went to channel 1, and the devices had to search for it ([#814](https://github.com/shakogegia/espnow2mqtt/issues/814)).
