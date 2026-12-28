### Added

- A row of [direct control](https://shakogegia.github.io/espnow2mqtt/direct-control#only-if) can act **only if** something else is true: it is dark, it is a certain time of the day, something is on or off, or a value is above or below a limit. So a motion sensor turns on the light in the evening and not during the day, also while Home Assistant is off. This needs the update of the bridge, and none of the devices ([#647](https://github.com/shakogegia/espnow2mqtt/issues/647)).
