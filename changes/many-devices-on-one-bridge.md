### Changed

- Devices with many sensors take less memory on the bridge, and [the guide](https://shakogegia.github.io/espnow2mqtt/boards#limits-of-one-bridge) says how many devices one bridge can take.

### Fixed

- After a power cut, devices behind relays come back within half a minute. They all tried again at the same moment, so with many of them it took minutes or didn't work at all. The devices need the new version for this.
- A bridge that has too little free memory for another device refuses it and says so. Before, it could run out of memory and restart again and again.
