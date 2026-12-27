### Fixed

- A device on a battery no longer empties it if its flash or its radio stops working. It used to start again every second for as long as it had power. Now it sleeps before each new try, for up to an hour ([#603](https://github.com/shakogegia/espnow2mqtt/issues/603)).
