### Fixed

- [Direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) turns a light, a pump or a fan off again even if it was out of reach when its time was over, or if the bridge restarted at that moment. A fan that follows a sensor also starts once it is back ([#498](https://github.com/shakogegia/espnow2mqtt/issues/498)).
- After a restart of the bridge, a device that is always on gets commands at once again. Before, the first one could take up to 50 seconds ([#499](https://github.com/shakogegia/espnow2mqtt/issues/499)).
