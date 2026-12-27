### Security

- A pairing code can now be as short as 6 random digits. Before, an attacker near you could find a short code while you paired a device. Update the bridge and the device for it. All its tests pass, but nobody has tried it on real boards yet ([#390](https://github.com/shakogegia/espnow2mqtt/issues/390)).

### Added

- The ESP-NOW page asks for the pairing code when a device needs one, and says why a code didn't work.

### Changed

- A device with a pairing code of less than 16 characters and firmware from before this version can't pair with an updated bridge. Install its firmware again first. Devices that are already paired keep working.
