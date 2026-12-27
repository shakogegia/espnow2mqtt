### Security

- A packet of a device that somebody sends again later no longer counts for its packet loss. Before, one old packet made a good connection look bad on the ESP-NOW page. It also no longer tells the bridge that the device is in direct range when an update chooses its way.
- An action that a device may run without an entity now also refuses details that name entities under a longer name, such as `add_entities`. If you use the blueprint, import it again.
