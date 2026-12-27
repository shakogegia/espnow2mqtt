### Added

- A bridge on a USB cable has a **Check for updates** button too. It says why if it can't look ([#474](https://github.com/shakogegia/espnow2mqtt/issues/474)).
- If ESPHome still has a bridge from its time on Wi-Fi, a message under **Settings > Repairs** offers to remove that old entry ([#474](https://github.com/shakogegia/espnow2mqtt/issues/474)).

### Fixed

- The firmware of a bridge on a USB cable no longer stays **Unknown** for 6 hours if the website can't be reached once, such as while Home Assistant starts. It tries again after a minute ([#474](https://github.com/shakogegia/espnow2mqtt/issues/474)).
