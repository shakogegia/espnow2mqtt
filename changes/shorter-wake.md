### Changed

- An ESPHome device with `sleep_when_delivered` turns its radio off up to 50 ms sooner, and one with `deep_sleep` starts faster because it checks its firmware only when it doesn't come from a sleep. The faster start needs one update over a cable ([#281](https://github.com/shakogegia/espnow2mqtt/issues/281)).
