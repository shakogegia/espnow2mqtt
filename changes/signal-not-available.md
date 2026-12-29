### Changed

- If a device is connected through an ESP8266, its page and **Find a good place** say **Not available** for the signal, because an ESP8266 can't measure it. **Not measured** stays for a signal that can still come. Only the integration needs the update.

### Fixed

- An update of a device over ESP-NOW doesn't make its packet loss look high for hours any more. The bridge needs the update for that, the devices don't.
