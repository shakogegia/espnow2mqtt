### Added

- A bridge on Wi-Fi takes its MQTT login and its backup key in a sealed form, with the new actions `seal_key`, `connect_mqtt_sealed` and `set_backup_key_sealed`. So Home Assistant can send them without showing them to its other integrations ([#795](https://github.com/shakogegia/espnow2mqtt/issues/795)). A bridge that you built in ESPHome gets them when you copy the lines under `actions:` from [`bridge.yaml`](https://github.com/shakogegia/espnow2mqtt/blob/stable/firmware/bridge.yaml) again.
