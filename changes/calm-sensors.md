### Changed

- A device that is always on sends its measurements at most 4 times per second, each time the newest ones. Before, a fast sensor such as a radar could slow down the other devices of the bridge. Buttons, contacts and switches stay as fast as they are. Install the new firmware on the device for this ([#451](https://github.com/shakogegia/espnow2mqtt/issues/451)).
