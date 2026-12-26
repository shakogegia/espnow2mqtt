### Added

- A device can be a [humidifier](https://shakogegia.github.io/espnow2mqtt/devices#humidifiers) or a dehumidifier, with a target humidity and modes. Thermostats can have a target humidity too ([#151](https://github.com/shakogegia/espnow2mqtt/issues/151)).
- A device can be a water heater, with modes such as eco, the target temperature and the temperature of the water ([#153](https://github.com/shakogegia/espnow2mqtt/issues/153)).
- A device can have a [date, a time or both](https://shakogegia.github.io/espnow2mqtt/devices#dates-and-times) that you set in Home Assistant, such as the time when a pump starts ([#152](https://github.com/shakogegia/espnow2mqtt/issues/152)).
- A device can be an [infrared remote](https://shakogegia.github.io/espnow2mqtt/devices#infrared) for a television, an air conditioner or a fan. Home Assistant's integrations for these brands use it, so you need no codes. It can also hear the buttons of an old remote ([#148](https://github.com/shakogegia/espnow2mqtt/issues/148)).
- A device can be an [alarm panel](https://shakogegia.github.io/espnow2mqtt/devices#alarm-panels). It guards on its own while Home Assistant is off, and only the device knows the code ([#154](https://github.com/shakogegia/espnow2mqtt/issues/154)).
- A device can show or say [messages](https://shakogegia.github.io/espnow2mqtt/devices#messages) that an automation sends to it, such as on a display ([#155](https://github.com/shakogegia/espnow2mqtt/issues/155)).
- A tag on your keys or in your car can say if it is [home or away](https://shakogegia.github.io/espnow2mqtt/devices#presence) ([#156](https://github.com/shakogegia/espnow2mqtt/issues/156)).
- The bridge [tells devices the time](https://shakogegia.github.io/espnow2mqtt/devices#dates-and-times), so a clock or a timer needs no clock chip. The bridge gets it from the Home Assistant integration.
