### Changed

- A device with a weak signal uses a relay nearby and the bridge at the same time, and no longer goes back and forth between them. It has to send fewer packets again, so it reacts faster and saves battery. You don't have to set anything, and it works with older bridges and relays, but the device itself needs the new version ([#400](https://github.com/shakogegia/espnow2mqtt/issues/400)).
