### Changed

- An ESP32 gets a new firmware much faster ([#380](https://github.com/shakogegia/espnow2mqtt/issues/380)). The bridge sends it in frames of 1000 bytes instead of 200 and at 12 Mbit/s instead of 1, and the device erases its flash in bigger steps. If the signal is too weak for that, the device goes back to the old way by itself. Update the bridge first, and then the device: only its next update after that is faster.
- An ESP8266 gets the higher rate too, but no longer frames, which it can't receive.
- If you build a bridge with your own config, add `max_payload_size: 1042` under `espnow:` for the longer frames.
