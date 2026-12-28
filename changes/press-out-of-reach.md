### Fixed

- A light that you turn off with a button while it is out of reach no longer stays on when direct control would have turned it off later. The bridge does it as soon as the light is back ([#674](https://github.com/shakogegia/espnow2mqtt/pull/674)).
- After a press that a light or a blind has missed, the next press works again. It did nothing before, because the bridge believed that the first one had worked ([#674](https://github.com/shakogegia/espnow2mqtt/pull/674)).
