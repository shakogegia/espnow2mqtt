### Fixed

- A contact that wakes an ESPHome device with `sleep_when_delivered` reaches Home Assistant at once. It waited for the slowest sensor of the device before, and for the whole `run_duration` if one didn't answer.
