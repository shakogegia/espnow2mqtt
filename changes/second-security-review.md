### Security

- Results of a second security review inside the project, of what was added since 0.5.0 ([#279](https://github.com/shakogegia/espnow2mqtt/issues/279)). None of them opens a door or gives away a key:
  - Home Assistant passes on only the topics of a bridge from a USB cable, and nothing else with its login.
  - Names of devices and bridges can't put links or pictures into Home Assistant's messages under **Repairs** and in the setup of a new bridge.
  - ESPHome and the library warn if a device with an alarm panel has no [pairing code](https://github.com/shakogegia/espnow2mqtt/blob/main/docs/pairing.md).
  - A picture of a camera counts only if it is at most 6 seconds old when it arrives, like an event.
  - A release is packaged without a token that can change the repository.
- The [design](https://github.com/shakogegia/espnow2mqtt/blob/main/docs/design.md#what-this-does-not-protect-against) says more about what isn't protected: a strong signal during pairing, the first connection to a new bridge, bridges on a USB cable, and the updates of the bridge.
