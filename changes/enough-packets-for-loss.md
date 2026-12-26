### Changed

- The bridge tells the packet loss of a device only after 20 of its packets have arrived. Before, one lost packet looked like a bad connection for a while after each restart of the bridge ([#300](https://github.com/shakogegia/espnow2mqtt/issues/300)).
