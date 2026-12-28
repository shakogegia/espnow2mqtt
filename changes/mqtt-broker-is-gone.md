### Changed

- If Home Assistant loses the MQTT broker, the ESP-NOW page says what to check and links to the MQTT integration. The activity lists when the broker went and came back.
- After a window closes, the keyboard goes on at the button that opened it. A device's page starts at its title, and on the way back, the list starts at that device.

### Fixed

- After a restart of the MQTT broker, the ESP-NOW page no longer says that the bridge went offline, and no longer offers to replace it.
- A device that should report several times a minute is no longer said to report `at least every less than a minute`.
