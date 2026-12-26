### Added

- A sensor can [control a light without Home Assistant](https://shakogegia.github.io/espnow2mqtt/actions#without-home-assistant) too, not only a button. Motion turns on a light, humidity a fan, or bright light closes a blind ([#273](https://github.com/shakogegia/espnow2mqtt/issues/273)).
- What a button or a sensor turns on can turn off again by itself: some time after the press or the motion, or when the value is low enough. This also works after a restart of the bridge. Update the bridge and the integration for it ([#273](https://github.com/shakogegia/espnow2mqtt/issues/273)).
- **Direct control** is also on the page of the light, and you can change what is there, or control several lights at once ([#273](https://github.com/shakogegia/espnow2mqtt/issues/273)).
- A button can turn on a light with a brightness that you choose, or make it brighter or darker, without Home Assistant ([#273](https://github.com/shakogegia/espnow2mqtt/issues/273)).

### Changed

- If you forget a device and pair it again, what it controls directly is still there. For a button or a sensor, the page asks first if it is still the same device ([#273](https://github.com/shakogegia/espnow2mqtt/issues/273)).
