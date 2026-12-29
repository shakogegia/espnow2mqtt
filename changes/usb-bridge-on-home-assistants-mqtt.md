### Changed

- A bridge on a USB cable talks to the broker through the connection of Home Assistant's MQTT integration, and no longer through a second connection with that integration's login ([#795](https://github.com/shakogegia/espnow2mqtt/issues/795)). You don't have to change anything. The broker now has no last will for such a bridge. So if Home Assistant ends without a word, such as in a power cut, the bridge stays `online` on MQTT until Home Assistant is back.
