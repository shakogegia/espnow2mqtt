### Fixed

- If a device needs two relays in a row, its signal is now the one at the first of them, where its packets go. Before, it was from the last one, so it could look excellent for a way that the packets didn't take ([#565](https://github.com/shakogegia/espnow2mqtt/issues/565)).
- The signal of a device that two relays hear no longer comes and goes.
- During an update, the ESP-NOW page no longer asks to keep a device near the bridge that is behind a relay.
