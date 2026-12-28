### Changed

- The bridge's card has the button **Settings** for its LED, antenna, channel, connection and backup key. They were behind the pencil, below the name, and on a phone **Save** was off the screen.
- **Replace** and **Forget device** on the page of a device are buttons with a name. Before, they were icons, and a phone didn't say what they do.
- Without a bridge, the ESP-NOW page says what a bridge is, and leads to all the ways to install one, also on a USB cable or a network cable.
- The icon that opens a device or a bridge in Home Assistant is Home Assistant's own, and no longer a gear.
- While the page looks for a device, it links to how a device that was paired before starts pairing.
- The windows of the ESP-NOW page are wider on a computer, so most texts fit on one line, and the names of buttons stay on one line on a phone too.

### Fixed

- The activity no longer lists `cleared Warning flag`, which ESPHome writes as a warning when a problem is over, nor that a device had no bridge for a while.
- In Safari, the arrow of a list such as **Area** no longer touches the edge.
- The window for direct control says `°C`, and no longer `°c`.
