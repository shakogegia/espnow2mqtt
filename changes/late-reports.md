### Fixed

- A leak, door or motion sensor on a battery that reports while Home Assistant or the MQTT broker is away tries again after 1 minute, then after 2, 4, 8 and so on. Before, it slept for its whole time, which is up to 6 hours in the examples, and Home Assistant didn't know about the leak or the open door until then ([#328](https://github.com/shakogegia/espnow2mqtt/issues/328)).
- A device keeps the firmware that it has just installed if Home Assistant or the MQTT broker is away at its first start. Before, it went back to the old one ([#325](https://github.com/shakogegia/espnow2mqtt/issues/325)).
