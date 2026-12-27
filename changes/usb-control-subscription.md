### Fixed

- A bridge on a USB cable listens to all controls of its devices, also with more than about 300 of them. Before, the ones above that did nothing in Home Assistant. It needs less memory for them, too. Update the integration and the bridge for this ([#383](https://github.com/shakogegia/espnow2mqtt/issues/383)).
