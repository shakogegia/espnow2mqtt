### Changed

- A device that you build in ESPHome now gets the code of the latest release, the same one that the bridge and the integration have. The guides, the examples, the converter and the configs from the ESP-NOW page use `@stable` for that. Before, they used `@main`, which also has what isn't released yet. A config with `@main` keeps working, and [Which code a device gets](https://shakogegia.github.io/espnow2mqtt/esphome#source) says how to change it ([#538](https://github.com/shakogegia/espnow2mqtt/issues/538)).
