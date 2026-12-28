### Added

- Home Assistant now makes the backup of a bridge that you built in ESPHome too, without a key in your YAML. A new board can then take over with all devices, also from a bridge on Wi-Fi to one on a network cable. Copy the lines under `actions:` from the new [`bridge.yaml`](https://github.com/shakogegia/espnow2mqtt/blob/stable/firmware/bridge.yaml) for that, and [the guide](https://shakogegia.github.io/espnow2mqtt/backup#back-up-the-bridge-s-keys) says how ([#541](https://github.com/shakogegia/espnow2mqtt/issues/541)).
