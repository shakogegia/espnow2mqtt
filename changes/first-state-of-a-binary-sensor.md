### Fixed

- An ESPHome device sends the first state of a binary sensor also if it finds it out only after its start, as with the filter `delayed_on_off` or a presence radar. Before, Home Assistant showed **Unknown** until the next change, and a contact with a filter on a sleeping device never arrived. Install the new version on the device for this ([#585](https://github.com/shakogegia/espnow2mqtt/issues/585)).
- A binary sensor that ESPHome doesn't know any more becomes unknown in Home Assistant too, and no longer keeps its last state.
