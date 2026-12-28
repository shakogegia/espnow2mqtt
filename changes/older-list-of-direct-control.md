### Fixed

- Two quick changes of direct control no longer undo each other. When the broker was slow, it could return the older list after the newer change, and the next change then started from that ([#686](https://github.com/shakogegia/espnow2mqtt/pull/686)).
