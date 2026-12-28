### Security

- A [template that a device sends](https://shakogegia.github.io/espnow2mqtt/device-actions#templates) with an action could do more in Home Assistant than the page of the device and the guide said. This affects the Home Assistant integration in the versions 0.37.0 to 0.40.0, and only a paired device with bad firmware could use it, if you had allowed it at least one action or event. If you allowed any, update the integration. The firmware of the bridge and of your devices can stay for this. Templates have no loops, `set` or macros any more.
- A new device with the same name as an older one no longer takes over the older one's actions in Home Assistant.
- The log that a device sends to Home Assistant leaves out what ESPHome hides, such as the name of the Wi-Fi network, and says `(hidden)`. Install new firmware on a device that sends its log.
