### Changed

- Updates through a relay take much less time ([#492](https://github.com/shakogegia/espnow2mqtt/issues/492)). A relay passes on long and fast packets too, and sends them straight to the device, so that nothing gets lost without notice. The bridge, the relay and the device need this version for all of it. A new bridge or relay alone already helps a little. If a device reaches several relays, its updates now go through an ESP32 and not an ESP8266, because an ESP8266 can only pass on short packets.

### Fixed

- An update no longer stops for a while when all its data goes to a relay that has just lost its power ([#495](https://github.com/shakogegia/espnow2mqtt/issues/495)).
