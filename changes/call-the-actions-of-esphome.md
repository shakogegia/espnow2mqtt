### Security

- Home Assistant gives a bridge on Wi-Fi its MQTT login and its backup key through the actions that ESPHome's integration makes for the bridge, and seals them so that only the bridge can read them ([#795](https://github.com/shakogegia/espnow2mqtt/issues/795)). Before, the integration took the connection to the bridge out of ESPHome's integration.

### Changed

- **A bridge on Wi-Fi needs version 0.48.0 for a new MQTT login or another backup key.** Install its update. With older firmware, **Connect** on its card and the setup of a new bridge say so, and everything else works as before.
- **A bridge that you built in ESPHome needs new lines in its config** before Home Assistant can give it the backup key or choose the channel of one on a network cable: copy the lines under `actions:` from [`bridge.yaml`](https://github.com/shakogegia/espnow2mqtt/blob/stable/firmware/bridge.yaml) or [`bridge-ethernet.yaml`](https://github.com/shakogegia/espnow2mqtt/blob/stable/firmware/bridge-ethernet.yaml) again, and install it. A backup key in the config itself needs nothing.
- The setup of a bridge on Wi-Fi no longer changes what ESPHome's integration has. If ESPHome ignores the bridge, or still has its encryption key from before a new installation, the form [says what to do there](https://shakogegia.github.io/espnow2mqtt/troubleshooting#esphome-entry).
