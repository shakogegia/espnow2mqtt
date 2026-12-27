### Changed

- The bridge finds the fastest rate at which a new firmware gets through to a device: 11, 5.5 or 1 Mbit/s ([#470](https://github.com/shakogegia/espnow2mqtt/issues/470)). Before, it only tried 12 Mbit/s, and a device that didn't get that had to do with the slowest rate. This needs only a new bridge.
- After a bad moment on the radio, a device goes back to the fast way to get its new firmware. Before, it stayed slow until the end. The device needs the new version for this, so it helps from the update after that.
- The recent activity also says how fast a download was, and how the bridge sent it.
