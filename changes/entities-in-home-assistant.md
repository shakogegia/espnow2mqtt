### Fixed

- A sensor whose unit doesn't fit its device class now shows up in Home Assistant, without the device class. Home Assistant refused it before. That was so for the formaldehyde of ESPHome's `sfa30`, and for a temperature in `C` in place of `°C` ([#595](https://github.com/shakogegia/espnow2mqtt/issues/595)).
- A number with a `step` below 0.001 shows up too ([#595](https://github.com/shakogegia/espnow2mqtt/issues/595)).
- The main entity of a device, which has `name: None` in ESPHome, is now called "Lamp" in Home Assistant, and no longer "Lamp Lamp" ([#598](https://github.com/shakogegia/espnow2mqtt/issues/598)).
