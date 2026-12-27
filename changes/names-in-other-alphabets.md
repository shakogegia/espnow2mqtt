### Fixed

- In ESPHome, entities with names in other alphabets, such as `Температура` or `温度`, can no longer swap their history and automations when you add an entity or change the order in the YAML. With the next update of such a device, its entities without an `id` appear as new ones in Home Assistant once ([#589](https://github.com/shakogegia/espnow2mqtt/issues/589)).
