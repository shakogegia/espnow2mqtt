### Fixed

- The [estimate of how long a battery lasts](https://shakogegia.github.io/espnow2mqtt/battery#battery-life) holds after an update of the device or a new battery. Before, it forgot what it had learned, and one long wake, such as while the bridge restarts, could then take off months. Only the integration needs the update.
