### Changed

- An update goes on where it stopped if the device loses the connection, instead of from the beginning ([#488](https://github.com/shakogegia/espnow2mqtt/issues/488)). The bridge gives up only after 3 tries in a row that got no further. So updates also get through over a bad connection, only slower. This needs the new version on the device too.
