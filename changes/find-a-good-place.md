### Added

- **Find a good place** can beep for each answer of the device. The beep gets higher with a better signal, so you can look at the device and not at the phone ([#729](https://github.com/shakogegia/espnow2mqtt/issues/729)).

### Changed

- **Find a good place** checks the signal twice a second, or once if you choose that. Before, it was every 1.25 seconds. For twice a second, the bridge and the device need this version. An older device answers about once a second ([#729](https://github.com/shakogegia/espnow2mqtt/issues/729)).
- A device that is always on gets the next command or state sooner when several follow each other within a second ([#729](https://github.com/shakogegia/espnow2mqtt/issues/729)).
