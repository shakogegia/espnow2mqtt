### Security

- A state that you allow one device to read goes only to that device. Before, your other paired devices got it too if they asked for it. If one of them did, the ESP-NOW page asks you if it may. With `mqtt_statestream`, every device can still read all that it shares. Update the integration and the bridge for this ([#560](https://github.com/shakogegia/espnow2mqtt/issues/560)).
