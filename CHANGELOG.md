# Changelog

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the versions follow [Semantic Versioning](https://semver.org/). A paired device with firmware from version 0.6.0 or later keeps working with every newer bridge, also before 1.0.0. The only exception is a security fix that can't be made in another way. Then the changelog says so at the top, and the ESP-NOW page names the devices that need new firmware.

One version number covers everything in the repo: the bridge, the ESPHome components and the device library.

## [Unreleased]

## [0.49.1] - 2026-12-30

The list of Wi-Fi channels for a bridge on a cable is easier to choose from.

You only need to update the Home Assistant integration. The bridge and your devices do the same as in 0.49.0.

### Changed

- The list of Wi-Fi channels for a bridge on a cable has groups: 1, 6 and 11, which are usually the best, then the others, and 12 and 13 under **Not allowed everywhere** ([#818](https://github.com/shakogegia/espnow2mqtt/pull/818)).

## [0.49.0] - 2026-12-30

You can choose the Wi-Fi channels 12 and 13 for a bridge on a USB or a network cable, in countries that allow them. [Try 1, 6 and 11 first](https://shakogegia.github.io/espnow2mqtt/bridge#channels-12-and-13): 12 and 13 help only if those are busy and your devices lose packets.

Update the Home Assistant integration and the bridge. Your devices need no update.

### Added

- For a bridge on a USB or a network cable, you can choose the Wi-Fi channels 12 and 13 yourself, in countries that allow them. It goes by the country that is set in Home Assistant, and the page says why they are missing where they are. A bridge never takes them by itself. [More about them](https://shakogegia.github.io/espnow2mqtt/bridge#channels-12-and-13). Update the integration and the bridge for this ([#814](https://github.com/shakogegia/espnow2mqtt/issues/814)).

### Fixed

- A bridge that changes from Wi-Fi to a cable stays on the channel of your router also if that is 12 or 13. Before, it went to channel 1, and the devices had to search for it ([#814](https://github.com/shakogegia/espnow2mqtt/issues/814)).

## [0.48.1] - 2026-12-29

**Find a good place** works better behind a relay with an ESP8266, and the list of connections always has every relay that is an ESP8266. The estimate of how long a battery lasts stays steady when a device gets an update.

Update the Home Assistant integration first, and then the bridge. Of your devices, only those that are relays have something new.

### Changed

- **Find a good place** says more behind a relay with an ESP8266, which can't measure the signal. In place of "Not available", it now goes by the checks that got an answer: Good, Fair or Weak, with a bar for each one, and the sound goes by them too. "Last answers: 9 of 10" is now "Answered: 9 of the last 10 checks" ([#809](https://github.com/shakogegia/espnow2mqtt/issues/809)).
- The message under **Settings > Repairs** about a bridge that is still in ESPHome after its [change to USB](https://shakogegia.github.io/espnow2mqtt/switch-connection#wifi-to-usb) says that **Learn more** opens ESPHome, where you delete the bridge.

### Fixed

- The [estimate of how long a battery lasts](https://shakogegia.github.io/espnow2mqtt/battery#battery-life) holds after an update of the device or a new battery. Before, it forgot what it had learned, and one long wake, such as while the bridge restarts, could then take off months. Only the integration needs the update.
- A bridge that [changes from Wi-Fi to USB](https://shakogegia.github.io/espnow2mqtt/switch-connection#wifi-to-usb) keeps its name under **Settings > Devices & services > ESP-NOW**. Before, it was called `USB bridge` there, with the end of its address.
- An ESP8266 that is a relay is always in the list of connections, in **Find a good place** and in the settings of a device. Before, the bridge knew it only after a device had used it, and forgot it when it restarted. Home Assistant now remembers relays by itself. With this version, a relay also says that it is one, so a new one is there right away ([#809](https://github.com/shakogegia/espnow2mqtt/issues/809)).

## [0.48.0] - 2026-12-29

The Home Assistant integration keeps out of the MQTT and ESPHome integrations, as the review for the HACS store asks. It asks for the MQTT login of a bridge itself, sends secrets to a bridge sealed, and no longer changes or removes the devices and entries that those two have. Bridges and devices that are set up keep working.

Update the Home Assistant integration and the bridge, in any order. A bridge on Wi-Fi needs this version before Home Assistant can give it a new MQTT login or another backup key. Your devices need the update only for the faster checks in **Find a good place**.

### Security

- Home Assistant gives a bridge on Wi-Fi its MQTT login and its backup key through the actions that ESPHome's integration makes for the bridge, and seals them so that only the bridge can read them ([#795](https://github.com/shakogegia/espnow2mqtt/issues/795)). Before, the integration took the connection to the bridge out of ESPHome's integration.

### Added

- **Find a good place** can check the signal four times a second, so you see a change sooner while you walk around with a device. Twice a second stays the default. The bridge and the device need this version for it ([#799](https://github.com/shakogegia/espnow2mqtt/issues/799)).
- A bridge on Wi-Fi takes its MQTT login and its backup key in a sealed form, with the new actions `seal_key`, `connect_mqtt_sealed` and `set_backup_key_sealed`. So Home Assistant can send them without showing them to its other integrations ([#795](https://github.com/shakogegia/espnow2mqtt/issues/795)). A bridge that you built in ESPHome gets them when you copy the lines under `actions:` from [`bridge.yaml`](https://github.com/shakogegia/espnow2mqtt/blob/stable/firmware/bridge.yaml) again.

### Changed

- Home Assistant asks for [the MQTT login of the bridge](https://shakogegia.github.io/espnow2mqtt/integration#mqtt-login) when you add your first bridge on Wi-Fi, or switch the first one from its USB cable to Wi-Fi. It keeps that login for your next bridge and for **Connect** on a bridge's card, and you change it with **Reconfigure** under **Settings > Devices & services > ESP-NOW**. Until now the integration took the login from Home Assistant's MQTT integration, which it must not do ([#795](https://github.com/shakogegia/espnow2mqtt/issues/795)). Bridges that are set up keep working, because each has its own copy of the login. After the update, the next new bridge, or **Connect** on a card, asks for the login once.
- **A bridge on Wi-Fi needs version 0.48.0 for a new MQTT login or another backup key.** Install its update. With older firmware, **Connect** on its card and the setup of a new bridge say so, and everything else works as before.
- **A bridge that you built in ESPHome needs new lines in its config** before Home Assistant can give it the backup key or choose the channel of one on a network cable: copy the lines under `actions:` from [`bridge.yaml`](https://github.com/shakogegia/espnow2mqtt/blob/stable/firmware/bridge.yaml) or [`bridge-ethernet.yaml`](https://github.com/shakogegia/espnow2mqtt/blob/stable/firmware/bridge-ethernet.yaml) again, and install it. A backup key in the config itself needs nothing.
- The setup of a bridge on Wi-Fi no longer changes what ESPHome's integration has. If ESPHome ignores the bridge, or still has its encryption key from before a new installation, the form [says what to do there](https://shakogegia.github.io/espnow2mqtt/troubleshooting#esphome-entry).
- The **ESP-NOW** page finds ESPHome as an app of Home Assistant by asking the Supervisor, and no longer through ESPHome's integration ([#795](https://github.com/shakogegia/espnow2mqtt/issues/795)). So it also finds the app if you never added a device under **ESPHome**. The app has to be started.
- **Home Assistant no longer removes anything from ESPHome's integration** ([#795](https://github.com/shakogegia/espnow2mqtt/issues/795)). You delete it there yourself, under **Settings > Devices & services > ESPHome**:
  - **Replace the old one**, for a device that was on Wi-Fi before, now asks you to delete the old device under ESPHome. The new one takes over its entity IDs, names and settings [as soon as it is gone](https://shakogegia.github.io/espnow2mqtt/esphome#replace).
  - After a bridge [changed from Wi-Fi to USB](https://shakogegia.github.io/espnow2mqtt/switch-connection#wifi-to-usb), a message under **Settings > Repairs** asks you to delete it from ESPHome. Before, Home Assistant did this, or the message had a button for it.
  - If a bridge can't change from USB to Wi-Fi, what ESPHome got for it stays there for your next try.
- A bridge on a USB cable talks to the broker through the connection of Home Assistant's MQTT integration, and no longer through a second connection with that integration's login ([#795](https://github.com/shakogegia/espnow2mqtt/issues/795)). You don't have to change anything. The broker now has no last will for such a bridge. So if Home Assistant ends without a word, such as in a power cut, the bridge stays `online` on MQTT until Home Assistant is back.

### Removed

- The pages of a device and of a bridge on Wi-Fi under **Settings > Devices & services > MQTT** have no link **Visit** to the **ESP-NOW** page any more. Those devices belong to Home Assistant's MQTT integration, and this integration no longer changes them ([#795](https://github.com/shakogegia/espnow2mqtt/issues/795)). A link from an earlier version stays. The page is in the sidebar, as before, and the bridge can bring the link back ([#797](https://github.com/shakogegia/espnow2mqtt/issues/797)).

### Fixed

- A device with a radio, such as a transmitter for 433 MHz, leaves Home Assistant completely when its bridge forgets it. The integration removes only its own entities for that, and Home Assistant's MQTT integration removes the device.

## [0.47.2] - 2026-12-29

An update of a device over ESP-NOW doesn't count in its packet loss any more, and the page says when a signal can't be measured.

Update the Home Assistant integration and the bridge. Your devices need no update.

### Changed

- If a device is connected through an ESP8266, its page and **Find a good place** say **Not available** for the signal, because an ESP8266 can't measure it. **Not measured** stays for a signal that can still come. Only the integration needs the update.

### Fixed

- An update of a device over ESP-NOW doesn't make its packet loss look high for hours any more. The bridge needs the update for that, the devices don't.

## [0.47.1] - 2026-12-29

The battery estimate says first how long the battery still lasts, and it is steadier in the first days of a device.

You only need to update the Home Assistant integration. The bridge and your devices do the same as in 0.47.0.

### Changed

- The [estimate of how long a battery lasts](https://shakogegia.github.io/espnow2mqtt/battery#battery-life) says first how long the battery still lasts, if the device reports its level. The text below says how much of the battery goes to the time awake, to deep sleep and to what a battery loses by itself, and how much longer it would last if the device needed less. Only the integration needs the update.
- The estimate counts 3% that a lithium battery loses by itself in a month, not 4%, so some batteries last a month or two longer in it.

### Fixed

- The estimate changes less in the first days of a device, because one long wake doesn't count for all of them any more. A hint says that it still learns.

## [0.47.0] - 2026-12-28

The [battery estimate](https://shakogegia.github.io/espnow2mqtt/battery) knows the current of 60 boards. And the update window of a device in Home Assistant shows when its firmware was built, and says if the update waits for the device.

Update the Home Assistant integration first, and then the bridge, which needs this version for the update window. Your devices need no update.

### Added

- The [estimate of how long a battery lasts](https://shakogegia.github.io/espnow2mqtt/battery#deep-sleep-current) knows the current of 60 boards in deep sleep, grouped by maker. It remembers which board you chose. You can also enter your own value, and the guide says how to measure it and how to add a board. Only the integration needs the update.

### Changed

- Home Assistant's update window shows when a firmware was built, such as `28 Dec 2026, 20:27`, and not a number such as `build 1798486061`. It also says that an update waits for the device, which starts it when it wakes up. The bridge needs its update for this.

### Fixed

- The estimate of how long a battery lasts follows after about six reports if you change how long the device sleeps. Before, it stayed wrong for up to a week. Only the integration needs the update.

## [0.46.0] - 2026-12-28

The list of devices shows [how long the rest of a battery lasts](https://shakogegia.github.io/espnow2mqtt/battery), and the estimate counts how often a device woke over a whole week.

Update the Home Assistant integration first, and then the bridge, which needs this version to count over a week. Your devices need no update.

### Added

- The list of devices shows how long the rest of a battery lasts, such as **10 months left**, under its level. It needs what you entered under **Estimate** on the page of the device.
- **Estimate**, for how long a battery lasts, can fill in the usual current in deep sleep of some common boards, if you don't know that of yours.

### Changed

- The estimate of a battery's life counts how often the device woke over the last week, also from a button or a door. It needs the update of the bridge.

## [0.45.0] - 2026-12-28

A bridge that you installed from the browser now takes only updates that this project signed. **Update the bridge while you can reach it**, on every board, because from this version on it checks its firmware at each start.

[Direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) can act only if something else is true, such as that it is dark. It says if an automation of Home Assistant does the same, and simple automations can move to it, so that they also work while Home Assistant is off.

Update the Home Assistant integration first, and then the bridge, which needs this version for **Only if**. Your devices need no update.

### Security

- A bridge that you installed from the browser now takes only updates that this project signed, over Wi-Fi, a network cable and USB. Before, somebody who broke into the website could have put their own firmware on it. You don't have to do anything: this update brings the check, and all later ones are signed. [How it works](https://shakogegia.github.io/espnow2mqtt/design#updates-of-the-bridge) ([#558](https://github.com/shakogegia/espnow2mqtt/issues/558)).

### Added

- Direct control says if an automation of Home Assistant does the same, because then both act and a light that toggles twice stays as it was. You can turn the automation off right there ([#649](https://github.com/shakogegia/espnow2mqtt/issues/649)).
- Automations that use only ESP-NOW devices can move to direct control, so that they also work while Home Assistant is off. The page lists them and fills in everything ([#649](https://github.com/shakogegia/espnow2mqtt/issues/649)).
- A row of [direct control](https://shakogegia.github.io/espnow2mqtt/direct-control#only-if) can act **only if** something else is true: it is dark, it is a certain time of the day, something is on or off, or a value is above or below a limit. So a motion sensor turns on the light in the evening and not during the day, also while Home Assistant is off. This needs the update of the bridge, and none of the devices ([#647](https://github.com/shakogegia/espnow2mqtt/issues/647)).
- The page of a device that sleeps says so next to when it was last seen, and about how often it reports, once it has done that regularly.
- [Direct control](https://shakogegia.github.io/espnow2mqtt/direct-control#find-the-right-button-and-light) finds the button that you mean: press it while the dialog listens, and select **Use**. **Blink** next to a light or a switch turns it off and on once, so you see which one it is. This needs only the update of the integration ([#646](https://github.com/shakogegia/espnow2mqtt/issues/646)).

### Changed

- **Pair new device** on the **ESP-NOW** page says that you can also press the reset button of a device that is already on, such as a board that you have just connected over USB.

### Fixed

- The estimate of how long a battery lasts no longer says a few days after you have tried the button or the contact of a device many times. It counts how often the device reports regularly, and waits until that is clear.

## [0.44.0] - 2026-12-28

A device can be a radio remote on 433 MHz: it [sends and hears the signals](https://shakogegia.github.io/espnow2mqtt/types#radio) of remotes for sockets, blinds and cooker hoods.

Update the Home Assistant integration first, then the bridge, and then the device that gets the radio. An older bridge can't show a device with a radio. Your other devices need no update.

### Added

- A device can send and hear the signals of radio remotes, such as those for sockets, blinds and cooker hoods on 433 MHz. ESPHome's `radio_frequency` entities work, with a simple module or a CC1101, and Home Assistant's own integrations have the codes. Update the bridge and the integration first ([#653](https://github.com/shakogegia/espnow2mqtt/issues/653)).

## [0.43.1] - 2026-12-28

A small change to the ESP-NOW page. You only need to update the Home Assistant integration. The bridge and your devices do the same as in 0.43.0.

### Changed

- The button **Pair new device** looks like Home Assistant's own **Add integration**.

## [0.43.0] - 2026-12-28

You can [move a device to another bridge](https://shakogegia.github.io/espnow2mqtt/another-bridge#move) without pairing it again. Its entities, its history and its permissions stay.

Update the Home Assistant integration first, and then both bridges. Your devices need no update.

### Added

- **Move** in the settings of a device gives it to [another bridge](https://shakogegia.github.io/espnow2mqtt/another-bridge#move) ([#760](https://github.com/shakogegia/espnow2mqtt/issues/760)). You don't have to pair it again, and its entities, its history and its permissions stay. If it doesn't reach the new bridge, it goes back by itself. Both bridges need this version, but the device doesn't.
- Direct control moves along when both devices have moved to the same bridge.

### Changed

- The guides for ESPHome name what you select in the new ESPHome Device Builder, from an empty config to **Plug into this computer**. So does the window after **Create it in ESPHome**.

### Fixed

- **Prepare it in ESPHome** says to remove `captive_portal` too. A config from ESPHome's own assistant has it, and ESPHome refused the device with it. The window also says that the page can make the whole config if you [enter the address of your ESPHome](https://shakogegia.github.io/espnow2mqtt/updates#esphome-address).

## [0.42.0] - 2026-12-28

The ESP-NOW page looks for a new version of the bridge by itself when you open it. It has one button for all changes of a device from ESPHome, and says more when an update fails. And the [config converter](https://shakogegia.github.io/espnow2mqtt/convert) keeps what a device does when the network comes or goes.

You only need to update the Home Assistant integration. The bridge and your devices do the same as in 0.41.0.

### Added

- The [config converter](https://shakogegia.github.io/espnow2mqtt/convert) keeps what a device does when the network comes or goes, such as a status light ([#741](https://github.com/shakogegia/espnow2mqtt/issues/741)). The actions under `on_connect` and `on_disconnect` of `wifi`, and under `on_client_connected` and `on_client_disconnected` of `api`, move to `on_connect` and `on_disconnect` of `espnow2mqtt_device`. Before, they were removed with a to-do.

### Changed

- The config converter says what Home Assistant has in place of a `wifi_signal` sensor and a `status` binary sensor ([#741](https://github.com/shakogegia/espnow2mqtt/issues/741)): the sensors "Signal strength", "Packet loss" and "Last seen" that the bridge gives each device.
- The ESP-NOW page looks for a new version of the bridge when you open it, so the button **Check for updates** on the bridge's card is gone.
- If a device has changes in ESPHome and could also get a newer espnow2mqtt, its page has one button for both. Before, it had two that did the same.
- If ESPHome can't build the firmware of a device, the page links to the device in ESPHome, where you see why. After an update that failed, it says what the device still runs.
- The key for updates is in the **Settings** of a device.

## [0.41.0] - 2026-12-28

**If you allowed a device to run actions or fire events, update the Home Assistant integration.** Templates that such a device sends could do more than the page said. This is about the versions 0.37.0 to 0.40.0.

**Find a good place** can now try each connection of a device, straight to the bridge or through a relay. A bridge on USB is found again when its port gets another name. And the ESP-NOW page says what to do when the MQTT broker is gone.

Update the integration first, and then the bridge, which needs this version to try each connection. Your devices keep working without an update. One that sends its log to Home Assistant needs this version to keep hidden texts out of that log.

### Security

- A [template that a device sends](https://shakogegia.github.io/espnow2mqtt/device-actions#templates) with an action could do more in Home Assistant than the page of the device and the guide said. This affects the Home Assistant integration in the versions 0.37.0 to 0.40.0, and only a paired device with bad firmware could use it, if you had allowed it at least one action or event. If you allowed any, update the integration. The firmware of the bridge and of your devices can stay for this. Templates have no loops, `set` or macros any more.
- A new device with the same name as an older one no longer takes over the older one's actions in Home Assistant.
- The log that a device sends to Home Assistant leaves out what ESPHome hides, such as the name of the Wi-Fi network, and says `(hidden)`. Install new firmware on a device that sends its log.

### Added

- **Find a good place** can try each way at the same place: straight to the bridge, or through one of your relays. It says if the device doesn't reach the bridge that way. It is only a test, so the device keeps its own connection. The bridge needs this version, and the devices need no new firmware ([#745](https://github.com/shakogegia/espnow2mqtt/issues/745)).

### Changed

- If Home Assistant loses the MQTT broker, the ESP-NOW page says what to check and links to the MQTT integration. The activity lists when the broker went and came back.
- After a window closes, the keyboard goes on at the button that opened it. A device's page starts at its title, and on the way back, the list starts at that device.
- The activity of the ESP-NOW page says only once that a device has warnings in its log, and leads to the device. The lines themselves are on its page, under **Warnings in its log**, so they no longer push out what happened.

### Fixed

- After a restart of the MQTT broker, the ESP-NOW page no longer says that the bridge went offline, and no longer offers to replace it.
- A device that should report several times a minute is no longer said to report `at least every less than a minute`.
- A bridge on USB is found again when its port gets another name, such as `/dev/ttyACM1` instead of `/dev/ttyACM0` after a restart of the computer. This works for boards whose chip has USB built in, such as an ESP32-S3, C3 or C6. Before, you had to select **Change the port**. ([guide](https://shakogegia.github.io/espnow2mqtt/troubleshooting#usb-bridge))

## [0.40.0] - 2026-12-28

One bridge holds up to 64 devices, in place of 32. And the card of a device has a button **Settings**, as the bridge has one, with its connection and **Replace** in a window.

Update the Home Assistant integration first, and then the bridge if you want more than 32 devices. Your devices need no update.

### Changed

- One bridge holds up to 64 devices, in place of 32, if its chip has enough free memory for them. [The guide](https://shakogegia.github.io/espnow2mqtt/boards#limits-of-one-bridge) says how much they need ([#383](https://github.com/shakogegia/espnow2mqtt/issues/383)).
- The bridge keeps a bit more memory free before it refuses a new device.
- The card of a device has the button **Settings**, as the bridge has one. Its window has the connection and **Replace**, which were buttons on the card.

### Fixed

- The ESP-NOW page sorts devices with numbers in their names in the right order, so that "Sensor 2" comes before "Sensor 10".

## [0.39.0] - 2026-12-28

The windows of the ESP-NOW page are wider, and the names of buttons stay on one line. The bridge's card has a button **Settings**, and the buttons for a device say what they do. The [config converter](https://shakogegia.github.io/espnow2mqtt/convert) understands more configs, and asks for a pairing code when a device opens a door.

For the new page, update the Home Assistant integration. The bridge and your devices do the same as in 0.38.0, so they need no update.

### Added

- The [config converter](https://shakogegia.github.io/espnow2mqtt/convert) asks for a [pairing code](https://shakogegia.github.io/espnow2mqtt/pairing#code) when the device opens a door or belongs to an alarm ([#737](https://github.com/shakogegia/espnow2mqtt/issues/737)). On Wi-Fi the password kept strangers out, and over ESP-NOW the code does.

### Changed

- A config with more than 64 entities now says what to do ([#730](https://github.com/shakogegia/espnow2mqtt/issues/730)). The [config converter](https://shakogegia.github.io/espnow2mqtt/convert) counts them and says how many to leave out, and the message of ESPHome gives the same advice.
- The bridge's card has the button **Settings** for its LED, antenna, channel, connection and backup key. They were behind the pencil, below the name, and on a phone **Save** was off the screen.
- **Replace** and **Forget device** on the page of a device are buttons with a name. Before, they were icons, and a phone didn't say what they do.
- Without a bridge, the ESP-NOW page says what a bridge is, and leads to all the ways to install one, also on a USB cable or a network cable.
- The icon that opens a device or a bridge in Home Assistant is Home Assistant's own, and no longer a gear.
- While the page looks for a device, it links to how a device that was paired before starts pairing.
- The windows of the ESP-NOW page are wider on a computer, so most texts fit on one line, and the names of buttons stay on one line on a phone too.

### Fixed

- The config converter lets what used a second clock use the first one ([#730](https://github.com/shakogegia/espnow2mqtt/issues/730)). Before, a display with `id(sntp_time).now()` was left with a to-do when the config also had a `homeassistant` clock. The first clock also takes the time zone of the second if it has none.
- The config converter refuses a config with `libretuya`, the older name of the LibreTiny chips, which have no ESP-NOW ([#730](https://github.com/shakogegia/espnow2mqtt/issues/730)).
- The activity no longer lists `cleared Warning flag`, which ESPHome writes as a warning when a problem is over, nor that a device had no bridge for a while.
- In Safari, the arrow of a list such as **Area** no longer touches the edge.
- The window for direct control says `°C`, and no longer `°c`.

## [0.38.0] - 2026-12-28

[Find a good place](https://shakogegia.github.io/espnow2mqtt/range) checks the signal twice a second, and can beep for each answer, so you can look at the device and not at your phone.

Update the Home Assistant integration first, and then the bridge. For a check twice a second, the device needs this version too. An older device answers about once a second and keeps working without an update.

### Added

- **Find a good place** can beep for each answer of the device. The beep gets higher with a better signal, so you can look at the device and not at the phone ([#729](https://github.com/shakogegia/espnow2mqtt/issues/729)).

### Changed

- **Find a good place** checks the signal twice a second, or once if you choose that. Before, it was every 1.25 seconds. For twice a second, the bridge and the device need this version. An older device answers about once a second ([#729](https://github.com/shakogegia/espnow2mqtt/issues/729)).
- A device that is always on gets the next command or state sooner when several follow each other within a second ([#729](https://github.com/shakogegia/espnow2mqtt/issues/729)).

## [0.37.0] - 2026-12-28

After a power cut, devices behind relays come back within half a minute, also when there are many. A bridge on a network cable can be [installed from the browser](https://shakogegia.github.io/espnow2mqtt/ethernet-browser). A device that is far away can use [Long Range mode](https://shakogegia.github.io/espnow2mqtt/range#long-range-mode), which is an experiment and off until you turn it on. And the area of an ESPHome device comes to Home Assistant.

Update the Home Assistant integration first, then the bridge, and then the devices that are to use something new. Devices behind relays need the new version to come back faster. The others keep working without an update.

### Added

- The `area` under `esphome:` puts a new device into that area of Home Assistant, as on Wi-Fi ([#723](https://github.com/shakogegia/espnow2mqtt/issues/723)). In Arduino it is `.area` next to `.name`. This needs a bridge with version 0.37.0 or newer. One from 0.32.0 on leaves the area out, and an older one refuses the device, so update the bridge first.
- A bridge on a network cable can be [installed from the browser](https://shakogegia.github.io/espnow2mqtt/ethernet-browser), for the WT32-ETH01, the Olimex ESP32-POE, the LilyGO T-ETH-Lite and the Waveshare ESP32-S3-ETH. It needs no YAML, and gets its updates in Home Assistant ([#541](https://github.com/shakogegia/espnow2mqtt/issues/541)).
- A device that is far away can use the ESP32's [Long Range mode](https://shakogegia.github.io/espnow2mqtt/range#long-range-mode), which is slower and reaches about twice as far. Turn it on for the bridge on the ESP-NOW page and for the device with `long_range: true`. It is an experiment, and off until you turn it on ([#542](https://github.com/shakogegia/espnow2mqtt/issues/542)).
- `espnow2mqtt_device.call` and `espnow2mqtt_device.event` take [`data_template` and `variables`](https://shakogegia.github.io/espnow2mqtt/device-actions#templates), as `homeassistant.action` does on Wi-Fi ([#717](https://github.com/shakogegia/espnow2mqtt/issues/717)). Home Assistant fills the templates in with the variables of the device. A template can't read states. This needs the integration, and any bridge can do it.
- The [page that converts a config](https://shakogegia.github.io/espnow2mqtt/convert) keeps `data_template` and `variables`. Before, it left such an action to you.

### Changed

- Devices with many sensors take less memory on the bridge, and [the guide](https://shakogegia.github.io/espnow2mqtt/boards#limits-of-one-bridge) says how many devices one bridge can take.

### Fixed

- After a power cut, devices behind relays come back within half a minute. They all tried again at the same moment, so with many of them it took minutes or didn't work at all. The devices need the new version for this.
- A bridge that has too little free memory for another device refuses it and says so. Before, it could run out of memory and restart again and again.

## [0.36.0] - 2026-12-28

A device can [fire an event in Home Assistant](https://shakogegia.github.io/espnow2mqtt/device-actions#fire-an-event), so automations that start from an ESPHome event stay as they are. And the page of a device says why the bridge can't use its new firmware.

Update the Home Assistant integration first, and then the bridge. Your devices keep working without an update. A device that fires events needs a build with this version.

### Added

- A device can [fire an event in Home Assistant](https://shakogegia.github.io/espnow2mqtt/device-actions#fire-an-event) with `espnow2mqtt_device.event`, as `homeassistant.event` does on Wi-Fi ([#712](https://github.com/shakogegia/espnow2mqtt/issues/712)). So the automations that start from such an event stay as they are. Home Assistant asks first if the device may do it. This needs the integration, and any bridge can do it.
- The [page that converts a config](https://shakogegia.github.io/espnow2mqtt/convert) changes `homeassistant.event` by itself.
- The page of a paired device says why the bridge can't use its new firmware, such as with a kind of entity that needs a newer bridge. Until now, its values just stopped.
- The ESP-NOW page says to update the bridge first, before a device gets a version that is newer than its bridge.

### Changed

- The [page that converts a config](https://shakogegia.github.io/espnow2mqtt/convert) writes a `homeassistant.action` for several entities as one `espnow2mqtt_device.call` for each of them ([#715](https://github.com/shakogegia/espnow2mqtt/issues/715)). Before, it left that to you.

### Fixed

- The robot vacuum in [Types](https://shakogegia.github.io/espnow2mqtt/types) works with ESPHome, which refused the ID `pause`.

## [0.35.0] - 2026-12-28

Home Assistant can run [actions with values](https://shakogegia.github.io/espnow2mqtt/types#actions) on a device and flash a light. You can choose if a device connects straight to the bridge or through a relay. You can move to another board while the old bridge still works. And a bridge that you built in ESPHome gets a backup without a key in your YAML.

Update the Home Assistant integration first, and then the bridge. Your devices keep working without an update.

### Added

- The integration makes an action of Home Assistant for each [action with values](https://shakogegia.github.io/espnow2mqtt/types#actions) of a device, such as `espnow2mqtt.hall_display_show`, with a field for each value ([#652](https://github.com/shakogegia/espnow2mqtt/issues/652)).
- Home Assistant can run an [action with several values](https://shakogegia.github.io/espnow2mqtt/types#actions) on a device, such as a text and for how long to show it ([#652](https://github.com/shakogegia/espnow2mqtt/issues/652)). In ESPHome, the `actions` of `api:` move under `espnow2mqtt_device:`. An automation gives the values as JSON over MQTT. The bridge needs this version too.
- Home Assistant now makes the backup of a bridge that you built in ESPHome too, without a key in your YAML. A new board can then take over with all devices, also from a bridge on Wi-Fi to one on a network cable. Copy the lines under `actions:` from the new [`bridge.yaml`](https://github.com/shakogegia/espnow2mqtt/blob/stable/firmware/bridge.yaml) for that, and [the guide](https://shakogegia.github.io/espnow2mqtt/backup#back-up-the-bridge-s-keys) says how ([#541](https://github.com/shakogegia/espnow2mqtt/issues/541)).
- You can choose how a device connects: straight to the bridge, or through one of your relays. **Automatic** stays the default. If your choice doesn't work, the device uses another way until it does. Only the bridge needs an update. [Choose the way yourself](https://shakogegia.github.io/espnow2mqtt/relay#choose) ([#683](https://github.com/shakogegia/espnow2mqtt/issues/683)).
- An automation can flash a light of an ESPHome device with `flash: short` or `flash: long`, and the light then goes back to what it did before ([#610](https://github.com/shakogegia/espnow2mqtt/issues/610)). It needs `flash_lights: true` on the device. **Update the bridge before the device**, because a bridge before 0.32.0 refuses such a device. [Read more](https://shakogegia.github.io/espnow2mqtt/types#flash).
- You can move to another board while the old bridge still works: click the pencil on its card, and then **Replace**. Before, the button only appeared once the bridge was offline. [Read more](https://shakogegia.github.io/espnow2mqtt/backup#replace-a-broken-bridge).

### Changed

- The [page that converts a config](https://shakogegia.github.io/espnow2mqtt/convert) moves the `actions` of `api:` under `espnow2mqtt_device:` by itself, if the device can take them as they are ([#652](https://github.com/shakogegia/espnow2mqtt/issues/652)). Before, it only said to do that.

### Fixed

- The recent activity could say "null now runs ..." for a device whose description Home Assistant doesn't have.
- The list of devices in **Replace** for a device could show another device than the one that takes the place, if you had chosen two of them and another device appeared meanwhile.
- The dialog of direct control took back the light that was chosen when Home Assistant found another device meanwhile.
- Two quick changes of direct control no longer undo each other. When the broker was slow, it could return the older list after the newer change, and the next change then started from that ([#686](https://github.com/shakogegia/espnow2mqtt/pull/686)).
- A select with more than 255 options made a device that can't start. The check of the YAML now says so before the build.

## [0.34.0] - 2026-12-28

A device now says why it started, and sends the warnings and errors of its log to the ESP-NOW page. If it is always on, you can read its whole log there without a cable. In ESPHome, a switch, a number, a select, a button or a text can control an entity in Home Assistant. And the bridge can use a [network cable](https://shakogegia.github.io/espnow2mqtt/ethernet) instead of Wi-Fi.

Update the Home Assistant integration first, then the bridge, and then your other devices. What you don't update keeps working, but only an updated device sends its log and says why it started.

### Added

- [Print a case](https://shakogegia.github.io/espnow2mqtt/enclosure#external-antenna) for a bridge with an external antenna. It has a hole for an SMA or RP-SMA connector and room for the cable ([#676](https://github.com/shakogegia/espnow2mqtt/issues/676)).
- The bridge can use a network cable instead of Wi-Fi, on a board with a network socket. It then has a Wi-Fi channel of its own, as on a USB cable, so your devices don't have to search for it when the router changes its channel. You build it in ESPHome, and [the guide](https://shakogegia.github.io/espnow2mqtt/ethernet) has the lines for common boards. [Tell us](https://github.com/shakogegia/espnow2mqtt/issues/541) if it works for you ([#541](https://github.com/shakogegia/espnow2mqtt/issues/541)).
- A switch, a number, a select, a button or a text in ESPHome can control an entity in Home Assistant: give it `platform: espnow2mqtt_device` and an `entity_id`, as with `platform: homeassistant` on Wi-Fi. It shows the state that Home Assistant has, and runs an action when you change it. [Control an entity](https://shakogegia.github.io/espnow2mqtt/device-actions#control-an-entity) has examples.
- The ESP-NOW page lists a device under **Needs attention** when it crashed, hung or lost its voltage three times or more in a row ([#539](https://github.com/shakogegia/espnow2mqtt/issues/539)).
- Settings of ESPHome's entities that got lost before now work in Home Assistant ([#587](https://github.com/shakogegia/espnow2mqtt/issues/587)): `mode: password` of a text, `mode: box` and `mode: slider` of a number, `assumed_state` of a switch, and `disabled_by_default` of every entity. **If a device uses one of them, update the bridge before the device**, because a bridge before 0.32.0 refuses such a device. Arduino has `hints` for them. [Read more](https://shakogegia.github.io/espnow2mqtt/types#hints).
- The page of a device that is always on shows its log as it is written, without a cable. `live_log: true` in the YAML of an ESPHome device, or `.live_log = true` in an Arduino sketch, gives the device the switch **Live log**. While it is on, the device sends every line, and it turns itself off after 10 minutes. Update the integration, the bridge and the device for this ([#539](https://github.com/shakogegia/espnow2mqtt/issues/539)).
- A device says why it started: it got power, it was reset, it restarted itself, it crashed, it hung, or its voltage fell too low. The ESP-NOW page lists it in the activity, and each device has an entity **Start** for automations. Update the integration, the bridge and the device for this ([#539](https://github.com/shakogegia/espnow2mqtt/issues/539)).
- A device sends the warnings and errors of its log, such as a sensor that doesn't answer, and the ESP-NOW page lists them in the activity. ESPHome devices do it by themselves, and `send_warnings: false` turns it off. An Arduino sketch calls `device.warn()` or `device.error()`. Update the integration, the bridge and the device for this ([#539](https://github.com/shakogegia/espnow2mqtt/issues/539)).

### Changed

- [Convert an existing config](https://shakogegia.github.io/espnow2mqtt/convert) keeps a switch, a number, a select, a button or a text that controlled Home Assistant, and only changes its platform. Before, it removed them.

### Fixed

- A light that you turn off with a button while it is out of reach no longer stays on when direct control would have turned it off later. The bridge does it as soon as the light is back ([#674](https://github.com/shakogegia/espnow2mqtt/pull/674)).
- After a press that a light or a blind has missed, the next press works again. It did nothing before, because the bridge believed that the first one had worked ([#674](https://github.com/shakogegia/espnow2mqtt/pull/674)).

## [0.33.0] - 2026-12-27

Each row of [direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) has a button to try it, and one button can now open, stop and close a blind. **Find a good place** shows live how well a device is heard while you walk around with it. A device can have 64 sensors. And in ESPHome, a sensor can have the state of an entity in Home Assistant.

Update the Home Assistant integration first, and then the bridge. Your devices keep working without an update. An ESP8266 should get it too, so that it doesn't forget its bridge when the power fails. If it doesn't come back after that update, pair it again.

### Added

- [Direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) has two new things for a single button. **Toggle** can turn the light off again after a time, so a press turns the light of the stairs on for 5 minutes and a press in that time turns it off at once. **One button** runs a blind: each press does the next of open, stop, close and stop. Both need this firmware on the bridge, and the dialog offers them only then ([#576](https://github.com/shakogegia/espnow2mqtt/issues/576)).
- A device takes ESPHome's own `infrared` entities, the ones with the platform `ir_rf_proxy` ([#658](https://github.com/shakogegia/espnow2mqtt/issues/658)). Without lists they go to [Home Assistant](https://shakogegia.github.io/espnow2mqtt/types#infrared) like everything that has a name. Before, ESPHome only warned that it can't show them.
- **Find a good place** on the page of a device shows live how well the bridge or a relay hears it, so that you can walk around with your phone and see where it works best. This needs the new firmware on the bridge, and none on the devices ([how](https://shakogegia.github.io/espnow2mqtt/range#place), [#578](https://github.com/shakogegia/espnow2mqtt/issues/578)).
- A sensor, a binary sensor or a text sensor in ESPHome can have the state of an entity in Home Assistant: give it `platform: espnow2mqtt_device` and an `entity_id`, as with `platform: homeassistant` on Wi-Fi. A display then uses it like any other sensor, without `watch` and a lambda. [Read a state](https://shakogegia.github.io/espnow2mqtt/device-actions#read-a-state) has an example.
- Each row of [direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) has a **Try it now** button. The bridge then does what it does after a press or when the sensor notices something, so you see if it works without a walk to the button. The row also says when the bridge last ran it, and why it did nothing: the light was not listening, or it is no longer paired. That is in **Recent activity** too. Both need this firmware on the bridge ([#575](https://github.com/shakogegia/espnow2mqtt/issues/575), [#573](https://github.com/shakogegia/espnow2mqtt/issues/573)).

### Changed

- [Convert an existing config](https://shakogegia.github.io/espnow2mqtt/convert) only changes the platform of a sensor that read Home Assistant. It no longer makes a template and a `watch` of it.
- ESPHome refuses a device that reads more states of Home Assistant than fit into one packet. Before, the device said so in its log and read none of them.
- A device can have up to 64 sensors with usual names, and not only about 35. Before, ESPHome refused a device whose names, units and icons took more than 2,048 bytes together. Now they can take 4,096. Such a device needs a bridge with this version or later, so update the bridge first ([#593](https://github.com/shakogegia/espnow2mqtt/issues/593)).

### Fixed

- Direct control with the coldest white of a light can be changed again. The page refused to save it for some lights ([#670](https://github.com/shakogegia/espnow2mqtt/pull/670)).
- An ESP8266 no longer forgets its bridge if the power fails while it saves. With ESPHome that could happen at any start or command, and in a sketch about once in 90 of them. The device now keeps two copies of its pairing, and with ESPHome it no longer erases its flash for every command. The first start after the update moves the pairing to its new place. If a device doesn't come back after it, or if you go back to an older version on an ESP8266 with ESPHome, [pair it again](https://shakogegia.github.io/espnow2mqtt/pairing): turn on **Pair new devices** and hold **FLASH** for 3 seconds ([#547](https://github.com/shakogegia/espnow2mqtt/issues/547)).
- A device with ESPHome starts also if a name has `e2m_` after another sign, such as `💧 e2m_tank` ([#670](https://github.com/shakogegia/espnow2mqtt/pull/670)).

## [0.32.0] - 2026-12-27

[Direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) can now set the speed of a fan, the position of a blind and the color of a light. The page of a device that sleeps estimates how long its battery lasts. And a state that you allow one device to read no longer goes to the others.

Update the Home Assistant integration first, and then the bridge. Your devices keep working without an update. Those on a battery should get it too, because it keeps a fault of the flash or the radio from emptying the battery.

After the update, the ESP-NOW page may ask you if a device may read a state that it has read until now. Allow it there if it should.

### Security

- A state that you allow one device to read goes only to that device. Before, your other paired devices got it too if they asked for it. If one of them did, the ESP-NOW page asks you if it may. With `mqtt_statestream`, every device can still read all that it shares. Update the integration and the bridge for this ([#560](https://github.com/shakogegia/espnow2mqtt/issues/560)).

### Added

- The page of a device that sleeps estimates how long its battery lasts, and says if the time awake or deep sleep uses more of it ([#540](https://github.com/shakogegia/espnow2mqtt/issues/540)).
- For those who build on the protocol: a description can end with extras, which is the room for the fields of later versions. The bridge skips an extra that it doesn't know, so a newer device no longer has to hide a new field in an old one ([#568](https://github.com/shakogegia/espnow2mqtt/issues/568)).
- [Direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) can turn a fan on at a speed, move a blind to a position such as half open, and turn a light on in a warm or cold white or in a color. The dialog shows a field for each of these when everything that you ticked can do it. It needs no new firmware on the bridge ([#577](https://github.com/shakogegia/espnow2mqtt/issues/577)).

### Fixed

- A device on a battery no longer empties it if its flash or its radio stops working. It used to start again every second for as long as it had power. Now it sleeps before each new try, for up to an hour ([#603](https://github.com/shakogegia/espnow2mqtt/issues/603)).
- [Convert an existing config](https://shakogegia.github.io/espnow2mqtt/convert) also takes a sensor with `entity_id` and `attribute` in front of `platform` ([#641](https://github.com/shakogegia/espnow2mqtt/issues/641)). Before, it asked you to change the config by hand.
- Two rows of direct control that you turn off right after each other both stay off ([#640](https://github.com/shakogegia/espnow2mqtt/issues/640)). Before, the first one could be on again.

## [0.31.0] - 2026-12-27

A row of [direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) now has a switch that turns it off for a while. The page of a device that sleeps shows how long it is awake. And several fixes bring entities to Home Assistant that were missing or had the wrong name.

Update the Home Assistant integration first, and then the bridge. Paired devices keep working without an update. They need one only to show how long they are awake, and for the names of sub-devices in ESPHome.

If a device has firmware from before 0.21.0 and a pairing code, it needs new firmware over a cable before it can pair again. It stays paired until then.

### Security

- A bridge no longer gives the old kind of answer to a device that pairs with a code. Until now it did if the code had 16 characters or more, and somebody near you who asked during those two minutes could take that answer home and try codes against it. That is harmless with 16 random characters, but not with a long code that is easy to guess. Only a device with firmware from before 0.21.0 and a pairing code notices: before it can pair again, it needs new firmware over a cable. A device that is paired stays paired ([#561](https://github.com/shakogegia/espnow2mqtt/issues/561)).

### Added

- A switch on each row of [direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) turns it off for a while, without removing it. So a light can stop following its motion sensor during a party, and follow it again with one click. Home Assistant keeps what is turned off, also over a restart and when a board is replaced. It needs no new firmware on the bridge ([#574](https://github.com/shakogegia/espnow2mqtt/issues/574)).
- The page of a device that sleeps shows how long it is awake each time, and how often. Update the integration, the bridge and the device for this ([#540](https://github.com/shakogegia/espnow2mqtt/issues/540)).
- The guide for a bridge built in ESPHome shows how it [connects to a broker with TLS](https://shakogegia.github.io/espnow2mqtt/install#tls). Home Assistant points there when its MQTT integration uses a certificate or WebSockets, which a bridge from the browser can't use ([#559](https://github.com/shakogegia/espnow2mqtt/issues/559)).

### Changed

- A bridge whose start fails because it can't use its flash starts again by itself after 1, 5 and 15 minutes. Before, it stayed offline until somebody turned its power off and on ([#602](https://github.com/shakogegia/espnow2mqtt/issues/602)).

### Fixed

- With several bridges, a device that you moved to another bridge and then forgot there no longer comes back after a restart of its first bridge. And a device is no longer unavailable because its first bridge announced it after the MQTT broker lost its messages ([#533](https://github.com/shakogegia/espnow2mqtt/issues/533)).
- A sensor whose unit doesn't fit its device class now shows up in Home Assistant, without the device class. Home Assistant refused it before. That was so for the formaldehyde of ESPHome's `sfa30`, and for a temperature in `C` in place of `°C` ([#595](https://github.com/shakogegia/espnow2mqtt/issues/595)).
- A number with a `step` below 0.001 shows up too ([#595](https://github.com/shakogegia/espnow2mqtt/issues/595)).
- The main entity of a device, which has `name: None` in ESPHome, is now called "Lamp" in Home Assistant, and no longer "Lamp Lamp" ([#598](https://github.com/shakogegia/espnow2mqtt/issues/598)).
- New firmware that changes the kind of one entity and adds another could leave an entity out in Home Assistant until its next restart. The bridge also needs about 22 KB less memory for such a change ([#606](https://github.com/shakogegia/espnow2mqtt/issues/606)).
- In ESPHome, the entities of a sub-device now have its name in front, such as "Bath Fan" and "Hall Fan". Before, both were called "Fan" ([#604](https://github.com/shakogegia/espnow2mqtt/issues/604)).
- ESPHome now says before the install if a device has more entities than a bridge can keep. Before, such a device was installed and then didn't start. About 35 sensors fit ([#592](https://github.com/shakogegia/espnow2mqtt/issues/592)).
- A device with a `select` or an `event` starts even if one of its options is longer than 63 bytes. Home Assistant shows the first 63 bytes of it ([#592](https://github.com/shakogegia/espnow2mqtt/issues/592)).

## [0.30.0] - 2026-12-27

[Updates over ESP-NOW](https://shakogegia.github.io/espnow2mqtt/updates) get through a weak signal faster, and no longer take many minutes when two relays are near the device.

Update the Home Assistant integration first, then the bridge, then your relays, and then your other devices. What you don't update keeps working.

### Changed

- Updates get through a weak signal faster. In a simulation of a very weak signal, an update through a relay takes 1 min 8 s instead of 2 min 4 s, and one without a relay 1 min 6 s instead of 1 min 25 s. A device with a weak signal also finds out sooner that a relay near it is the better way ([#551](https://github.com/shakogegia/espnow2mqtt/issues/551)). Update the bridge first, then the relays, and then the devices.

### Fixed

- An update no longer takes many minutes if two relays are near the device, and the first one hears it only now and then ([#551](https://github.com/shakogegia/espnow2mqtt/issues/551)).
- The recent activity says that packets got lost "more than 1000 times" when the device has stopped counting. Before, it said "1023 times" ([#551](https://github.com/shakogegia/espnow2mqtt/issues/551)).

## [0.29.0] - 2026-12-27

[Direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) is easier to read and to set up, a spare board can [become a relay from the browser](https://shakogegia.github.io/espnow2mqtt/relay#browser), and what you build in ESPHome now comes from the latest release. There is also a promise: [paired devices keep working](https://shakogegia.github.io/espnow2mqtt/bridge#devices-keep-working) with every newer bridge.

Update the Home Assistant integration first, and then the bridge. Your devices and relays need the new version only for the changes that say so.

**Before you update a device with entity names in other alphabets**, such as `Температура`: its entities without an `id` appear as new ones in Home Assistant once.

### Security

- A packet of a device that somebody sends again later no longer counts for its packet loss. Before, one old packet made a good connection look bad on the ESP-NOW page. It also no longer tells the bridge that the device is in direct range when an update chooses its way.
- An action that a device may run without an entity now also refuses details that name entities under a longer name, such as `add_entities`. If you use the blueprint, import it again.

### Added

- The **ESP-NOW** page lists all [direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) of a bridge below the devices, once there is some. You can add, change and remove it there, for any two devices ([#543](https://github.com/shakogegia/espnow2mqtt/issues/543)).
- Direct control can turn a light off again after any time up to a day. Choose **Another time** under **After**. Before, there were nine times to choose from ([#543](https://github.com/shakogegia/espnow2mqtt/issues/543)).
- A fan that follows a measurement can run on for a while: choose a time under **After that**. So it stops 10 minutes after the humidity is down, not at once ([#543](https://github.com/shakogegia/espnow2mqtt/issues/543)).
- **Undo** brings back direct control that you removed. It is in the message at the bottom for a few seconds ([#543](https://github.com/shakogegia/espnow2mqtt/issues/543)).
- A device can show which one it is, such as with a blinking LED. If it has a button with the class `identify`, its page under **ESP-NOW** has **Show which one it is**. The test device and the examples for the ESP8266 and for a device on mains power have it ([how](https://shakogegia.github.io/espnow2mqtt/esphome#identify), [#579](https://github.com/shakogegia/espnow2mqtt/issues/579)).
- A spare board can extend the range without ESPHome: the ready sensor from the browser has a switch **Relay** in Home Assistant, and works as a relay without any sensor, too ([how](https://shakogegia.github.io/espnow2mqtt/relay#browser), [#335](https://github.com/shakogegia/espnow2mqtt/issues/335)).
- An ESPHome device can have such a switch with `relay_switch` ([more](https://shakogegia.github.io/espnow2mqtt/relay#browser)).
- The **ESP-NOW** page says if a bridge sends with low power because its board needs that, so that you know why its range is shorter ([#545](https://github.com/shakogegia/espnow2mqtt/issues/545)).

### Changed

- A device that you build in ESPHome now gets the code of the latest release, the same one that the bridge and the integration have. The guides, the examples, the converter and the configs from the ESP-NOW page use `@stable` for that. Before, they used `@main`, which also has what isn't released yet. A config with `@main` keeps working, and [Which code a device gets](https://shakogegia.github.io/espnow2mqtt/esphome#source) says how to change it ([#538](https://github.com/shakogegia/espnow2mqtt/issues/538)).
- **Direct control** is easier to read. Each row has what starts it on the left and what it does on the right, without the name of the device whose page you are on. Lights that do the same after the same press share a row and change together. Below a sensor is its value now, and below a button when it was last pressed. A row also says if its light or its sensor has fallen silent ([#543](https://github.com/shakogegia/espnow2mqtt/issues/543)).
- The dialog for direct control lists the lights to tick, so several take no more steps than one. What to do is a row of buttons, what can start it is sorted by device, and a line says what the choice for **And then** means. The dialog also says if a light already does something else after the same press, because the new entry takes its place ([#543](https://github.com/shakogegia/espnow2mqtt/issues/543)).
- There is now a promise for your devices: a paired device with firmware from version 0.6.0 or later keeps working with every newer bridge. Before, the changelog said that any version before 1.0.0 could make you update all of them. The only exception is a security fix that can't be made in another way, and [Your devices keep working](https://shakogegia.github.io/espnow2mqtt/bridge#devices-keep-working) has the details ([#538](https://github.com/shakogegia/espnow2mqtt/issues/538)).

### Fixed

- An ESPHome device sends the first state of a binary sensor also if it finds it out only after its start, as with the filter `delayed_on_off` or a presence radar. Before, Home Assistant showed **Unknown** until the next change, and a contact with a filter on a sleeping device never arrived. Install the new version on the device for this ([#585](https://github.com/shakogegia/espnow2mqtt/issues/585)).
- A binary sensor that ESPHome doesn't know any more becomes unknown in Home Assistant too, and no longer keeps its last state.
- In ESPHome, entities with names in other alphabets, such as `Температура` or `温度`, can no longer swap their history and automations when you add an entity or change the order in the YAML. With the next update of such a device, its entities without an `id` appear as new ones in Home Assistant once ([#589](https://github.com/shakogegia/espnow2mqtt/issues/589)).
- In ESPHome, a device with a tag reader now also starts if one of its entities is called `Tag scanner` ([#591](https://github.com/shakogegia/espnow2mqtt/issues/591)).
- The ESP-NOW page no longer says that pairing is open on a bridge whose power failed during a pairing ([#582](https://github.com/shakogegia/espnow2mqtt/issues/582)).
- If a device needs two relays in a row, its signal is now the one at the first of them, where its packets go. Before, it was from the last one, so it could look excellent for a way that the packets didn't take ([#565](https://github.com/shakogegia/espnow2mqtt/issues/565)).
- The signal of a device that two relays hear no longer comes and goes.
- During an update, the ESP-NOW page no longer asks to keep a device near the bridge that is behind a relay.
- A new bridge on a USB cable finds out by itself if its board can only be heard at low power, as some small boards with an ESP32-C3 do. Before, no device could pair with such a bridge ([#530](https://github.com/shakogegia/espnow2mqtt/issues/530)).
- A bridge on a USB cable listens to all controls of its devices, also with more than about 300 of them. Before, the ones above that did nothing in Home Assistant. It needs less memory for them, too. Update the integration and the bridge for this ([#383](https://github.com/shakogegia/espnow2mqtt/issues/383)).

## [0.28.1] - 2026-12-27

Update the Home Assistant integration for the corrected **Connections**. Devices that are always on need the new version for the second fix. The bridge needs no update.

### Fixed

- **Connections** on the ESP-NOW page sorts the devices by the way of their latest packet: straight to the bridge, or through which relay. Before, it drew a chain of relays when a relay's own packets went through another one, although no packet took that way ([#527](https://github.com/shakogegia/espnow2mqtt/issues/527)).
- A device that is always on reports all its states at once after you forget it and pair it again, and after the bridge has started again. Before, a lamp could stay unknown in Home Assistant until somebody switched it. The devices need the new version for this, the bridge doesn't ([#525](https://github.com/shakogegia/espnow2mqtt/issues/525)).

## [0.28.0] - 2026-12-27

This version makes the bridge more reliable when something else is off: [direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) goes on while the MQTT server is away, and devices report all their states again once an hour.

Update the Home Assistant integration first, then the bridge, then your relays, and then your other devices. The fixes for direct control need only the new bridge. What you don't update keeps working.

### Added

- A device that is always on reports all its states again once an hour. If your MQTT broker loses them, such as a Mosquitto without `persistence true` when it restarts, a lamp no longer stays unknown in Home Assistant until somebody switches it. The devices need the new version for this, the bridge doesn't ([#521](https://github.com/shakogegia/espnow2mqtt/issues/521)).

### Fixed

- [Direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) by a sensor also works without Home Assistant in a home with many values ([#517](https://github.com/shakogegia/espnow2mqtt/issues/517)).
- A bridge with [direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) no longer restarts every 15 minutes while the MQTT server is off. That interrupted direct control for a moment, and Home Assistant never heard of what had changed meanwhile ([#519](https://github.com/shakogegia/espnow2mqtt/issues/519)).
- A device behind a [relay](https://shakogegia.github.io/espnow2mqtt/relay) no longer loses the bridge for about 2 seconds when the relay itself gets no answer for a moment ([#503](https://github.com/shakogegia/espnow2mqtt/issues/503)).
- If you turn off a light, a pump or a fan that [direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) turned on, and it is out of reach at that moment, the bridge turns it off as soon as it is back. Before, it stayed on ([#509](https://github.com/shakogegia/espnow2mqtt/issues/509)).
- A USB bridge answers again at once after its computer was off for more than 24 days. Before, somebody had to unplug it ([#512](https://github.com/shakogegia/espnow2mqtt/issues/512)).

## [0.27.0] - 2026-12-27

Updates through [a relay](https://shakogegia.github.io/espnow2mqtt/relay) take much less time. [Direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) turns a light or a pump off again even if it was out of reach at that moment or the bridge restarted.

Update the Home Assistant integration first, then the bridge, then your relays, and then your other devices. Updates through a relay are at their fastest once the bridge, the relay and the device all have this version. What you don't update keeps working.

### Changed

- Updates through a relay take much less time ([#492](https://github.com/shakogegia/espnow2mqtt/issues/492)). A relay passes on long and fast packets too, and sends them straight to the device, so that nothing gets lost without notice. The bridge, the relay and the device need this version for all of it. A new bridge or relay alone already helps a little. If a device reaches several relays, its updates now go through an ESP32 and not an ESP8266, because an ESP8266 can only pass on short packets.
- A device's page shows **Values and controls** above **Install new firmware**, unless the device was changed in ESPHome or needs a file for a new version ([#490](https://github.com/shakogegia/espnow2mqtt/issues/490)).

### Fixed

- [Direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) turns a light, a pump or a fan off again even if it was out of reach when its time was over, or if the bridge restarted at that moment. A fan that follows a sensor also starts once it is back ([#498](https://github.com/shakogegia/espnow2mqtt/issues/498)).
- After a restart of the bridge, a device that is always on gets commands at once again. Before, the first one could take up to 50 seconds ([#499](https://github.com/shakogegia/espnow2mqtt/issues/499)).
- An update no longer stops for a while when all its data goes to a relay that has just lost its power ([#495](https://github.com/shakogegia/espnow2mqtt/issues/495)).
- One odd message on the MQTT broker, such as half an emoji in a device's name, can no longer stop the whole **ESP-NOW** page ([#507](https://github.com/shakogegia/espnow2mqtt/issues/507)).
- After a restart of the bridge, the first press of a button with [direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) turns a light off if it is on. Before, only the second press did ([#505](https://github.com/shakogegia/espnow2mqtt/issues/505)).

## [0.26.0] - 2026-12-27

[Updates over ESP-NOW](https://shakogegia.github.io/espnow2mqtt/updates) no longer take many minutes or fail when a relay is near the device. They are faster on an ESP32, and go on where they stopped after a lost connection.

Update the Home Assistant integration first, then the bridge, and then your devices. The new bridge alone already fixes the updates next to a relay. The rest helps from the second update of a device on. Relays need no update, and what you don't update keeps working.

### Changed

- An update goes on where it stopped if the device loses the connection, instead of from the beginning ([#488](https://github.com/shakogegia/espnow2mqtt/issues/488)). The bridge gives up only after 3 tries in a row that got no further. So updates also get through over a bad connection, only slower. This needs the new version on the device too.
- Updates of an ESP32 take less time again ([#483](https://github.com/shakogegia/espnow2mqtt/issues/483)). A bridge on a USB cable reads the firmware from it much faster, so it no longer holds up the packets to the device. The encryption of long packets takes a fifth of the time, and a device asks for the next part before it writes the last one to its flash.
- The bridge sends a packet of a firmware again by itself if the device's radio didn't get it. Before, the device had to notice that.

### Fixed

- Updates of a device with a weak signal and a relay near it took many minutes, or failed with "The device lost the connection 3 times" ([#483](https://github.com/shakogegia/espnow2mqtt/issues/483)). The bridge kept going back to the direct way. Now it begins there, moves to the relay if too much gets lost, and stays there. This needs only a new bridge.
- A relay near an ESP8266 made its updates slower, because the bridge answered each request a second time through the relay ([#483](https://github.com/shakogegia/espnow2mqtt/issues/483)). This needs only a new bridge, too.

## [0.25.0] - 2026-12-27

The bridge's card on the ESP-NOW page has a [**Check for updates**](https://shakogegia.github.io/espnow2mqtt/bridge#updates) button, and the firmware of a bridge on a USB cable no longer stays **Unknown** for hours.

Update the Home Assistant integration first, and then the bridge. Your devices and relays need no update.

### Added

- The bridge's card on the **ESP-NOW** page has a **Check for updates** button, for bridges on USB and on Wi-Fi. It says what it found, or why it couldn't look ([#477](https://github.com/shakogegia/espnow2mqtt/issues/477)).
- A bridge on a USB cable has a **Check for updates** button too. It says why if it can't look ([#474](https://github.com/shakogegia/espnow2mqtt/issues/474)).
- If ESPHome still has a bridge from its time on Wi-Fi, a message under **Settings > Repairs** offers to remove that old entry ([#474](https://github.com/shakogegia/espnow2mqtt/issues/474)).

### Changed

- The page of a device behind a relay names the relay only once, under **Connected through** ([#481](https://github.com/shakogegia/espnow2mqtt/issues/481)).

### Fixed

- A device's page says **Changed in ESPHome** also after an edit that removes something from the YAML, such as the battery. ESPHome then deletes the last build, and the page needed that to recognize the device ([#484](https://github.com/shakogegia/espnow2mqtt/issues/484)).
- If Home Assistant can't ask ESPHome what has changed, the device's page says so, and why ([#484](https://github.com/shakogegia/espnow2mqtt/issues/484)).
- Home Assistant no longer offers a board as a new ESPHome device when it is a bridge on a USB cable or an ESP-NOW device now. A message from its time on Wi-Fi stayed on the MQTT broker ([#476](https://github.com/shakogegia/espnow2mqtt/issues/476)).
- The firmware of a bridge on a USB cable no longer stays **Unknown** for 6 hours if the website can't be reached once, such as while Home Assistant starts. It tries again after a minute ([#474](https://github.com/shakogegia/espnow2mqtt/issues/474)).

## [0.24.0] - 2026-12-27

Updates of an ESP32 over ESP-NOW stay fast when the signal is not the best. A device with a weak signal now uses [a relay](https://shakogegia.github.io/espnow2mqtt/relay) nearby and the bridge at the same time, so it reacts faster and saves battery.

Update the Home Assistant integration first, then the bridge, and then your devices. The new bridge alone already makes the next update of an ESP32 with version 0.23 faster. Relays need no update, and what you don't update keeps working.

### Changed

- A device with a weak signal uses a relay nearby and the bridge at the same time, and no longer goes back and forth between them. It has to send fewer packets again, so it reacts faster and saves battery. You don't have to set anything, and it works with older bridges and relays, but the device itself needs the new version ([#400](https://github.com/shakogegia/espnow2mqtt/issues/400)).
- The bridge finds the fastest rate at which a new firmware gets through to a device: 11, 5.5 or 1 Mbit/s ([#470](https://github.com/shakogegia/espnow2mqtt/issues/470)). Before, it only tried 12 Mbit/s, and a device that didn't get that had to do with the slowest rate. This needs only a new bridge.
- After a bad moment on the radio, a device goes back to the fast way to get its new firmware. Before, it stayed slow until the end. The device needs the new version for this, so it helps from the update after that.
- The recent activity also says how fast a download was, and how the bridge sent it.

## [0.23.1] - 2026-12-27

Update the Home Assistant integration for this. The bridge, your devices and relays need no update.

### Changed

- The page offers devices a new version of espnow2mqtt only if something for devices changed in it. Before, it offered every release, even one for the bridge alone ([#463](https://github.com/shakogegia/espnow2mqtt/issues/463)).

### Fixed

- After **Install from ESPHome** or **Choose file**, the page goes straight to the progress of the installation. Before, it asked for a moment to press **Install**, though the installation starts by itself ([#465](https://github.com/shakogegia/espnow2mqtt/issues/465)).

## [0.23.0] - 2026-12-27

An ESP32 gets new firmware over ESP-NOW much faster. The ESP-NOW page asks for the area of a new device, and there are more [examples](https://shakogegia.github.io/espnow2mqtt/examples) to start from, such as an electricity meter or the level of a tank.

Update the Home Assistant integration first, then the bridge, and then your devices. The first update of a device still takes as long as before, and the ones after it are faster. Relays need no update, and what you don't update keeps working.

An ESP32 keeps its old firmware if an update fails.

### Added

- The Arduino example `climate` measures temperature, humidity and air pressure with a BME280, on a battery. The guide shows [a sketch before and after the change](https://shakogegia.github.io/espnow2mqtt/arduino#change) from Wi-Fi and MQTT to the bridge ([#453](https://github.com/shakogegia/espnow2mqtt/issues/453)).
- The ESP-NOW page asks for the area of a device after pairing, next to its name. To change it later, click the pencil on the page of the device. The pencil of a bridge has the area too ([#447](https://github.com/shakogegia/espnow2mqtt/issues/447)).
- [Examples](https://shakogegia.github.io/espnow2mqtt/examples) for an electricity meter, the level of a tank, somebody in a room who sits still, and a garage door. **Create it in ESPHome** on the ESP-NOW page offers all but the garage door, which needs a pairing code ([#449](https://github.com/shakogegia/espnow2mqtt/issues/449)).

### Changed

- A device that is always on sends its measurements at most 4 times per second, each time the newest ones. Before, a fast sensor such as a radar could slow down the other devices of the bridge. Buttons, contacts and switches stay as fast as they are. Install the new firmware on the device for this ([#451](https://github.com/shakogegia/espnow2mqtt/issues/451)).
- ESPHome warns if nothing on a device has a `name`, because Home Assistant then has nothing of it to show ([#459](https://github.com/shakogegia/espnow2mqtt/issues/459)).
- An ESP32 gets a new firmware much faster ([#380](https://github.com/shakogegia/espnow2mqtt/issues/380)). The bridge sends it in frames of 1000 bytes instead of 200 and at 12 Mbit/s instead of 1, and the device erases its flash in bigger steps. If the signal is too weak for that, the device goes back to the old way by itself. Update the bridge first, and then the device: only its next update after that is faster.
- An ESP8266 gets the higher rate too, but no longer frames, which it can't receive.
- If you build a bridge with your own config, add `max_payload_size: 1042` under `espnow:` for the longer frames.

### Fixed

- A sketch with an ESP32 platform that is too old fails with one message that says what to change. Before, it failed with hundreds of errors that didn't name the cause ([#457](https://github.com/shakogegia/espnow2mqtt/issues/457)).
- An ESPHome that is too old says so, and which version it needs. Before, it only said `Component not found`, after an error in Python ([#455](https://github.com/shakogegia/espnow2mqtt/issues/455)).
- The page of a device shows the progress of a build in ESPHome, and why one failed, at its top, where the installation shows up next. After **Update** or **Install from ESPHome** it moves there. On a phone this was out of sight ([#445](https://github.com/shakogegia/espnow2mqtt/issues/445)).
- The ESP-NOW page no longer offers **Update** for a device that ESPHome doesn't have, such as one from Arduino, where it could only fail. It says how to update that device instead, and **Update them** leaves it out ([#442](https://github.com/shakogegia/espnow2mqtt/issues/442)).

## [0.22.0] - 2026-12-27

**Update** on the ESP-NOW page now gets the newest espnow2mqtt. Before, it could install the same version again. A new ESPHome device can start from [an example](https://shakogegia.github.io/espnow2mqtt/examples), such as a door contact or a light, and a new board can take the place of a broken one, with its history.

Update the Home Assistant integration first, and then the bridge. Install the new firmware on an ESP8266 that takes updates over ESP-NOW, so that it no longer slows down later updates by mistake. Other devices and relays need no update.

### Added

- The page of a device names its config in ESPHome and links to it. With ESPHome at its own address, the link opens the editor of that config ([#427](https://github.com/shakogegia/espnow2mqtt/issues/427)).
- A new board can take the place of a broken one. **Replace** on the page of a device gives another paired device its entity IDs, history, name and area, and moves what it controls directly. The bridge then forgets the old one ([#428](https://github.com/shakogegia/espnow2mqtt/issues/428)).
- **Create it in ESPHome** on the ESP-NOW page can start from an example, such as a door contact, a button or a light ([#423](https://github.com/shakogegia/espnow2mqtt/issues/423)). ESPHome then gets the whole config with your name, your chip and the key for updates, and its first lines say what to connect where.

### Changed

- The recent activity says where the time of a download went: how long the device's flash took, and how often packets got lost ([#439](https://github.com/shakogegia/espnow2mqtt/issues/439)).

### Fixed

- A device that you delete on its own page in Home Assistant stays away, because the bridge forgets it too ([#432](https://github.com/shakogegia/espnow2mqtt/issues/432)).
- The page of a device starts at its top, and going back brings you to the same place in the list ([#434](https://github.com/shakogegia/espnow2mqtt/issues/434)).
- On a phone, the icons on the page of a device no longer squeeze the text beside them.
- An ESP8266 no longer takes the time that its flash needs for lost packets, which made it ask for fewer packets at a time ([#439](https://github.com/shakogegia/espnow2mqtt/issues/439)).
- The [ESPHome examples](https://shakogegia.github.io/espnow2mqtt/examples) no longer use pins that the flash of an ESP32-C5 or the USB port of an ESP32-C3 needs ([#423](https://github.com/shakogegia/espnow2mqtt/issues/423)). An ESP32 keeps its pins, except that the second pin of a sensor is now GPIO5 instead of GPIO18.
- The dialog that switches a bridge from Wi-Fi to its USB cable says when something unexpected went wrong, instead of waiting forever ([#425](https://github.com/shakogegia/espnow2mqtt/issues/425)).
- **Update** and **Update them** let ESPHome get the newest code of espnow2mqtt first. ESPHome keeps its copy for a day, so an update soon after a release could install the same version again. If a config can't get a newer version, such as one with `@v0.20.0`, nothing is installed and the page says which line to change ([#436](https://github.com/shakogegia/espnow2mqtt/issues/436)).
- **Recent activity** says that a download took "41 seconds" instead of "0:41 minutes" ([#437](https://github.com/shakogegia/espnow2mqtt/issues/437)).

## [0.21.0] - 2026-12-27

The ESP-NOW page can now [create a new device in ESPHome](https://shakogegia.github.io/espnow2mqtt/esphome#first-device) for you. A [pairing code](https://shakogegia.github.io/espnow2mqtt/pairing) can be as short as 6 digits, and new firmware reaches your devices faster.

Keep a USB cable at hand for the first updates.

**Before you update the bridge:** a device with older firmware and a pairing code of less than 16 characters can't pair with the new bridge until you update that device. If it is already paired, it keeps working.

Update the Home Assistant integration first, then the bridge, and then your devices. Devices and relays that you don't update keep working, but a device needs the new firmware for the short codes and the faster updates.

### Security

- A pairing code can now be as short as 6 random digits. Before, an attacker near you could find a short code while you paired a device. Update the bridge and the device for it ([#390](https://github.com/shakogegia/espnow2mqtt/issues/390)).

### Added

- A device can notice that the bridge doesn't answer. In ESPHome, there are `on_connect`, `on_disconnect` and the condition `espnow2mqtt_device.connected`, and a status LED blinks. In Arduino, there is `device.connected()` ([#408](https://github.com/shakogegia/espnow2mqtt/issues/408)).
- The page that converts an ESPHome config changes `api.connected` and `wifi.connected` to that condition ([#408](https://github.com/shakogegia/espnow2mqtt/issues/408)).
- For a device that moves from Wi-Fi to the bridge, the ESP-NOW page opens the converter for its YAML and hands over the public key for updates ([#417](https://github.com/shakogegia/espnow2mqtt/issues/417)).
- The ESP-NOW page creates the config of a new device in ESPHome: give it a name, choose the chip, and it is ready to install ([#412](https://github.com/shakogegia/espnow2mqtt/issues/412)).
- For a device whose packets pass two relays, the ESP-NOW page says so, and names both if it knows them. It needs the new version on the bridge, and for the names also on the last relay ([#418](https://github.com/shakogegia/espnow2mqtt/issues/418), [#420](https://github.com/shakogegia/espnow2mqtt/issues/420)).
- The ESP-NOW page asks for the pairing code when a device needs one, and says why a code didn't work.
- After an update, the recent activity says how long the download took ([#403](https://github.com/shakogegia/espnow2mqtt/issues/403)).

### Changed

- The page of a device that uses a relay says that its way to the bridge can change ([#414](https://github.com/shakogegia/espnow2mqtt/issues/414)).
- Firmware for devices arrives faster over ESP-NOW, on ESP32 and ESP8266, also through relays. A device asks for up to five packets at once now, and falls back to one if they get lost. Update the bridge first. A device gets its first update after that at the old speed, because its old firmware fetches it ([#380](https://github.com/shakogegia/espnow2mqtt/issues/380)).
- A device with a pairing code of less than 16 characters and firmware from before this version can't pair with an updated bridge. Install its firmware again first. Devices that are already paired keep working.

### Fixed

- One wrong MQTT message no longer breaks the whole ESP-NOW page ([#410](https://github.com/shakogegia/espnow2mqtt/issues/410)).

## [0.20.0] - 2026-12-26

One button on the ESP-NOW page now updates every device that you changed in ESPHome or that can get a newer espnow2mqtt. The page of a device has its own **Update** button. For both, set up [updates over ESP-NOW](https://shakogegia.github.io/espnow2mqtt/updates#set-it-up-once) once.

Update the Home Assistant integration first, and then the bridge. Your devices and relays keep working and need no update.

### Added

- When a newer espnow2mqtt is out, the page of a device has an **Update** button next to it, if ESPHome can build its firmware ([#394](https://github.com/shakogegia/espnow2mqtt/issues/394)).
- **Update them** below the list of devices also installs what you changed in ESPHome ([#394](https://github.com/shakogegia/espnow2mqtt/issues/394)).

### Changed

- A bridge on Wi-Fi listens to all controls of a device with one MQTT subscription, instead of one for each. It needs less memory, and no control is left out when many devices have many controls ([#383](https://github.com/shakogegia/espnow2mqtt/issues/383)).
- The lines about a newer espnow2mqtt link to what's new in it. How to update by hand is there only for devices that need it ([#394](https://github.com/shakogegia/espnow2mqtt/issues/394)).
- A device that you changed in ESPHome says so in fewer words, and the warning for an ESP8266 has its own line ([#394](https://github.com/shakogegia/espnow2mqtt/issues/394)).
- **Install from ESPHome** stands out only if you changed the device in ESPHome. If the device has everything, the page says **Up to date with ESPHome** ([#394](https://github.com/shakogegia/espnow2mqtt/issues/394)).

### Fixed

- If the MQTT server doesn't keep all of a new firmware, devices are no longer offered it, and the older one stays ([#397](https://github.com/shakogegia/espnow2mqtt/issues/397)).

## [0.19.0] - 2026-12-26

The ESP-NOW page now shows which devices don't have your latest changes from ESPHome yet, and [one button installs them](https://shakogegia.github.io/espnow2mqtt/updates#build). It also always shows what a device is connected through.

Update the Home Assistant integration for this. If you have an ESP8266 that takes updates over ESP-NOW, update the bridge too: it can then tell you when the ESP8266 needs a reset first. Other devices and relays need no update.

### Added

- The ESP-NOW page shows **Update available** at a device whose YAML has changed in ESPHome since you installed its firmware, and the page of the device names the file. It goes away once the device has the changes ([#378](https://github.com/shakogegia/espnow2mqtt/issues/378)).
- The page of a device always shows what it is connected through: the bridge or a relay ([#387](https://github.com/shakogegia/espnow2mqtt/issues/387)).

### Changed

- **Set up the device** says that an ESP8266 needs a reset after its install over USB, and an update that fails without it says what to do. The card **Updates without a cable** links to the guide ([#385](https://github.com/shakogegia/espnow2mqtt/issues/385)).

## [0.18.0] - 2026-12-26

A new ESPHome device needs the USB cable only once: Home Assistant gives you the lines for its config, with your key for updates in them. An ESP8266 can now take updates over ESP-NOW too, if you turn that on.

Update the Home Assistant integration first, and then the bridge. Your devices and relays keep working and need no update.

**Updates of an ESP8266 are off by default.** They have only run on an emulated ESP8266 so far, and a failed one leaves the device dead until you connect it over USB. So turn them on only for a device that you can reach.

### Added

- An ESP8266 can take new firmware over ESP-NOW, too. This is off, and **[read about the risk](https://shakogegia.github.io/espnow2mqtt/updates#esp8266) before you turn it on**: it can't go back to its old firmware, so a bad update leaves it dead until you connect it over USB. Update the bridge and the integration first ([#180](https://github.com/shakogegia/espnow2mqtt/issues/180)).
- **Pair new device** has the lines for a new ESPHome device, with the key for updates over ESP-NOW in them. The device then needs the USB cable only once ([#371](https://github.com/shakogegia/espnow2mqtt/issues/371)).

### Changed

- The button **Build and install** is now called **Install from ESPHome**, so it's clear where the firmware comes from ([#376](https://github.com/shakogegia/espnow2mqtt/issues/376)).

## [0.17.0] - 2026-12-26

**Build and install** now also works if ESPHome runs in its own container or on another computer. [Tell Home Assistant its address](https://shakogegia.github.io/espnow2mqtt/updates#esphome-address) once.

Update the Home Assistant integration for this. The firmware of the bridge and of your devices has nothing new in this version.

### Added

- **Build and install** and **Update them** also work with an ESPHome in its own container or on another computer. Enter its address in the options of the integration, with a user name and password if it asks for them ([#366](https://github.com/shakogegia/espnow2mqtt/issues/366)).

### Fixed

- The gear of the integration under **Settings > Devices & services > ESP-NOW** opens its options, where you can turn off **Show problems under Repairs**. It opened the ESP-NOW page instead ([#367](https://github.com/shakogegia/espnow2mqtt/issues/367)).

## [0.16.0] - 2026-12-26

Keep your devices up to date without files: one button builds the firmware in ESPHome and sends it over ESP-NOW. This needs the ESPHome app in Home Assistant. If ESPHome runs somewhere else, you can still drop the file on the page. A device that was on Wi-Fi with ESPHome can keep its entities and history when it moves to the bridge.

Update the Home Assistant integration first, and then the bridge. Your devices keep working and need no update.

### Added

- The button **Build and install** on the page of a device builds its firmware in ESPHome and sends it over ESP-NOW, so you don't have to download a file and drop it on the page. It needs the ESPHome app in Home Assistant ([#354](https://github.com/shakogegia/espnow2mqtt/issues/354)).
- The website can change your ESPHome config for the bridge. [Paste it](https://shakogegia.github.io/espnow2mqtt/convert), and you see what goes, what is new and what is left for you. It runs in your browser, so nothing is sent ([#347](https://github.com/shakogegia/espnow2mqtt/issues/347)).
- A device that was on Wi-Fi with ESPHome can keep its entity IDs, its history, its names and its area when it moves to the bridge. Pair it, then select **Replace the old one** on its page under **ESP-NOW** ([#346](https://github.com/shakogegia/espnow2mqtt/issues/346)).
- The ESP-NOW page suggests a Wi-Fi channel for a bridge on a USB cable, and says why. The bridge listens for the Wi-Fi networks around it, and the page also looks at how well your devices get through. Click the pencil on the bridge's card, then **Change** next to **Wi-Fi channel**. The bridge needs this version first ([how](https://shakogegia.github.io/espnow2mqtt/bridge#its-wi-fi-channel), [#351](https://github.com/shakogegia/espnow2mqtt/issues/351)).
- A new bridge on a USB cable takes the quietest of the channels 1, 6 and 11 by itself, instead of always 1. A bridge that has devices stays on its channel. In your own ESPHome config, add `choose_channel: true` under `espnow2mqtt:` for this ([#351](https://github.com/shakogegia/espnow2mqtt/issues/351)).
- The button **Update them** below the list of devices updates all devices that can get a newer version of espnow2mqtt. ESPHome builds the firmware of one after the other, and the bridge sends it. It needs the ESPHome app in Home Assistant too ([#360](https://github.com/shakogegia/espnow2mqtt/issues/360)).

### Changed

- **Needs attention** on the ESP-NOW page is calmer and says what to do: lost packets are listed from 30%, and only if they last for half an hour. A silent relay is listed once, without the silent devices behind it. A low battery says to replace or charge it, and a device that stopped after a low battery says that the battery is probably empty ([#350](https://github.com/shakogegia/espnow2mqtt/issues/350)).
- If a config still has parts that need Wi-Fi, such as `api` or `ota`, the ESPHome component names all of them at once and links to what to use instead. Before, ESPHome only said that `api` requires `network` ([#361](https://github.com/shakogegia/espnow2mqtt/issues/361)).

### Fixed

- If packets get lost at a good signal, the page of a device on a USB bridge suggests to change the channel of the bridge, not of the router ([#351](https://github.com/shakogegia/espnow2mqtt/issues/351)).

## [0.15.0] - 2026-12-26

A bridge can change between Wi-Fi and a USB cable from Home Assistant, without a browser and without pairing your devices again. [Switch between Wi-Fi and USB](https://shakogegia.github.io/espnow2mqtt/switch-connection) says how.

Update the Home Assistant integration first, and then the bridge. Your devices keep working. For the fix for battery sensors below, install the new firmware on them too.

### Added

- A bridge on Wi-Fi can change to a USB cable from Home Assistant, without a browser and without pairing its devices again. Plug it into the computer that runs Home Assistant, and select its port under **Add a USB bridge**. If Home Assistant can't reach it over the cable, it goes back to Wi-Fi by itself. The bridge needs this version first ([how](https://shakogegia.github.io/espnow2mqtt/switch-connection#wifi-to-usb), [#303](https://github.com/shakogegia/espnow2mqtt/issues/303)).
- A bridge on a USB cable can change to Wi-Fi from the ESP-NOW page, without a browser and without pairing its devices again. Click the pencil on its card, then **Use it** next to **Wi-Fi**, and type the name and the password. Home Assistant installs the other firmware over the cable and sets it up. If the bridge can't get online, it goes back to its cable by itself. The bridge needs this version first ([how](https://shakogegia.github.io/espnow2mqtt/switch-connection#usb-to-wifi), [#340](https://github.com/shakogegia/espnow2mqtt/issues/340)).

### Changed

- The list of devices is easier to read: the relay of a device is under its signal, and a newer version of espnow2mqtt is mentioned once below the list and not in every row ([#330](https://github.com/shakogegia/espnow2mqtt/issues/330)).

### Fixed

- A leak, door or motion sensor on a battery that reports while Home Assistant or the MQTT broker is away tries again after 1 minute, then after 2, 4, 8 and so on. Before, it slept for its whole time, which is up to 6 hours in the examples, and Home Assistant didn't know about the leak or the open door until then ([#328](https://github.com/shakogegia/espnow2mqtt/issues/328)).
- A device keeps the firmware that it has just installed if Home Assistant or the MQTT broker is away at its first start. Before, it went back to the old one ([#325](https://github.com/shakogegia/espnow2mqtt/issues/325)).

## [0.14.0] - 2026-12-26

Direct control works reliably while Home Assistant is down, also with a bridge on a USB cable. You can choose the external antenna of a board on the **ESP-NOW** page, and see how well a relay hears the devices behind it.

Update the Home Assistant integration first, then the bridge, and then your relays if you have any. Other devices need no update and don't have to be paired again.

### Added

- Choose the external antenna on the **ESP-NOW** page, for [boards with a built-in antenna and a socket](https://shakogegia.github.io/espnow2mqtt/boards#antenna-pin), such as the Seeed Studio XIAO ESP32-C6. If Home Assistant can't reach the bridge with it, the bridge goes back to the antenna before ([#320](https://github.com/shakogegia/espnow2mqtt/issues/320)).
- The **ESP-NOW** page says when a newer version of espnow2mqtt is out than the one in a device, and [how to get it](https://shakogegia.github.io/espnow2mqtt/updates#new-version) ([#298](https://github.com/shakogegia/espnow2mqtt/issues/298)).
- The **ESP-NOW** page shows how well a [relay](https://shakogegia.github.io/espnow2mqtt/relay) hears each device behind it. The bridge and the relay need this version, and the devices behind the relay don't ([#301](https://github.com/shakogegia/espnow2mqtt/issues/301)).
- The pages of the bridge and of each device in Home Assistant have the link **Visit**, which opens them on the **ESP-NOW** page ([#314](https://github.com/shakogegia/espnow2mqtt/issues/314)).

### Changed

- Under **Settings > Devices & services > ESP-NOW**, the button **Add hub** is now **Add a Wi-Fi bridge** and says how to do it. Before, it only said that ESP-NOW is already set up. **Connect a USB bridge** next to it is now **Add a USB bridge** ([#309](https://github.com/shakogegia/espnow2mqtt/issues/309)).
- After you install new firmware on one of [several identical devices](https://shakogegia.github.io/espnow2mqtt/updates#identical), the others no longer say **Update available**. They say whose new firmware they can take too ([#298](https://github.com/shakogegia/espnow2mqtt/issues/298)).
- The bridge tells the packet loss of a device only after 20 of its packets have arrived. Before, one lost packet looked like a bad connection for a while after each restart of the bridge ([#300](https://github.com/shakogegia/espnow2mqtt/issues/300)).
- A bridge that changes from Wi-Fi to USB stays on the Wi-Fi channel that it used last, so its devices don't have to search for it. Update the bridge over Wi-Fi before you change it ([#312](https://github.com/shakogegia/espnow2mqtt/issues/312)).

### Fixed

- [Direct control](https://shakogegia.github.io/espnow2mqtt/direct-control) works reliably while Home Assistant or the MQTT broker is away. Before, most presses did nothing if one of the devices also measures something. With a bridge on a USB cable, that happened during every restart of Home Assistant ([#325](https://github.com/shakogegia/espnow2mqtt/issues/325)).
- Devices and relays stay on the bridge's channel while Home Assistant or the MQTT broker is away. Before, most of them searched all channels for the bridge again and again ([#325](https://github.com/shakogegia/espnow2mqtt/issues/325)).
- If another board takes the place of a USB bridge on a port with the same name, such as in Docker, Home Assistant now offers it updates too ([#323](https://github.com/shakogegia/espnow2mqtt/issues/323)).
- A bridge whose board needed low transmit power on Wi-Fi uses it on a USB cable too. Before, its devices might not hear its answers there ([#315](https://github.com/shakogegia/espnow2mqtt/issues/315)).

## [0.13.0] - 2026-12-26

Small boards with a weak radio, such as many with an ESP32-C3, are easier to pair. Sensors can control lights without Home Assistant, and what they turn on can turn off again by itself. The bridge answers devices faster. This version also has security fixes, so we recommend it for everyone.

Update the Home Assistant integration and the bridge. Paired devices keep working and don't have to be paired again. If a small board has trouble pairing, install the new firmware on it too.

### Security

- Fixes and stricter checks from a second security review inside the project ([#279](https://github.com/shakogegia/espnow2mqtt/issues/279)). Update the integration and the bridge to get them.
- ESPHome and the library warn if a device with an alarm panel has no [pairing code](https://github.com/shakogegia/espnow2mqtt/blob/main/docs/pairing.md).

### Added

- The Arduino examples also work on an ESP32-C5 ([#260](https://github.com/shakogegia/espnow2mqtt/issues/260)).
- If a new bridge can still get the devices of an earlier one, the **ESP-NOW** page asks before you pair a device with it, because the bridge can't do that afterwards ([#275](https://github.com/shakogegia/espnow2mqtt/issues/275)).
- The bridge's page in Home Assistant has the temperature of the bridge's chip. It is disabled at first, and a bridge with the first ESP32 doesn't have it ([how to turn it on](https://shakogegia.github.io/espnow2mqtt/bridge#chip-temperature), [#269](https://github.com/shakogegia/espnow2mqtt/issues/269)).
- A sensor can [control a light without Home Assistant](https://shakogegia.github.io/espnow2mqtt/direct-control) too, not only a button. Motion turns on a light, humidity a fan, or bright light closes a blind ([#273](https://github.com/shakogegia/espnow2mqtt/issues/273)).
- What a button or a sensor turns on can turn off again by itself: some time after the press or the motion, or when the value is low enough. This also works after a restart of the bridge. Update the bridge and the integration for it ([#273](https://github.com/shakogegia/espnow2mqtt/issues/273)).
- **Direct control** is also on the page of the light, and you can change what is there, or control several lights at once ([#273](https://github.com/shakogegia/espnow2mqtt/issues/273)).
- A button can turn on a light with a brightness that you choose, or make it brighter or darker, without Home Assistant ([#273](https://github.com/shakogegia/espnow2mqtt/issues/273)).
- A device on an ESP32 now lowers its transmit power by itself if the bridge doesn't hear it at full power. Some [small boards](https://shakogegia.github.io/espnow2mqtt/boards#small-boards) need that. Boards with a good radio keep their range ([#265](https://github.com/shakogegia/espnow2mqtt/issues/265)).
- The **LED** switch of the test device for ESP32 chips now turns on the LED of common boards. Before, it was **Test switch** and only showed up in the log ([#265](https://github.com/shakogegia/espnow2mqtt/issues/265)).
- Cameras that send single pictures, such as of a water meter. Home Assistant shows the last one with its time, and needs this project's integration for it. ESPHome gets them as [`cameras`](https://github.com/shakogegia/espnow2mqtt/blob/main/docs/types.md#cameras) with the action `espnow2mqtt_device.send_picture`, and there is [an example for an ESP32-CAM](https://github.com/shakogegia/espnow2mqtt/blob/main/examples/esphome/camera.yaml). Update the integration, the bridge and any relay before you install such a device ([#159](https://github.com/shakogegia/espnow2mqtt/issues/159)).
- **Replace** on the card of a bridge that is offline shows [how to replace it](https://shakogegia.github.io/espnow2mqtt/backup#replace-a-broken-bridge), step by step. The card of the new bridge then lists the devices that aren't back yet, and says when all are ([#271](https://github.com/shakogegia/espnow2mqtt/issues/271)).
- Robot vacuums, with their state, their fan speeds and the commands to start, pause, stop, dock, clean a spot and make a sound. ESPHome gets them as [`vacuums`](https://github.com/shakogegia/espnow2mqtt/blob/main/docs/types.md#robots), and there is [an example for a Roomba](https://github.com/shakogegia/espnow2mqtt/blob/main/examples/esphome/vacuum.yaml) ([#157](https://github.com/shakogegia/espnow2mqtt/issues/157)).
- Robot lawn mowers, with their state and the commands to start, pause, stop and dock. ESPHome gets them as [`lawn_mowers`](https://github.com/shakogegia/espnow2mqtt/blob/main/docs/types.md#robots), and there is [an example for a mower with buttons](https://github.com/shakogegia/espnow2mqtt/blob/main/examples/esphome/lawn-mower.yaml). Update the bridge before you install such a device ([#158](https://github.com/shakogegia/espnow2mqtt/issues/158)).

### Changed

- The bridge answers devices faster. An update over ESP-NOW should take about half as long, a press arrives sooner, and a device on a battery is awake for less time ([#277](https://github.com/shakogegia/espnow2mqtt/issues/277)).
- With PlatformIO, the Arduino examples and [the first device](https://shakogegia.github.io/espnow2mqtt/arduino) now use version 4 of Espressif's Arduino package, as in the Arduino IDE. The library also works with version 3 ([#260](https://github.com/shakogegia/espnow2mqtt/issues/260)).
- If you forget a device and pair it again, what it controls directly is still there. For a button or a sensor, the page asks first if it is still the same device ([#273](https://github.com/shakogegia/espnow2mqtt/issues/273)).
- The card of a bridge on the **ESP-NOW** page mentions the [backup key](https://shakogegia.github.io/espnow2mqtt/backup#backup-of-the-bridge) only if something is wrong with the backup. To copy the key, click the pencil on the card.
- The card of a bridge that is offline says since when, what to check and what it means for your devices. A restart no longer looks like a problem ([#270](https://github.com/shakogegia/espnow2mqtt/issues/270)).
- If a bridge has no backup or can't use it, its card says what that means for you and what to do ([#271](https://github.com/shakogegia/espnow2mqtt/issues/271)).
- An ESPHome device with `sleep_when_delivered` turns its radio off up to 50 ms sooner, and one with `deep_sleep` starts faster because it checks its firmware only when it doesn't come from a sleep. The faster start needs one update over a cable ([#281](https://github.com/shakogegia/espnow2mqtt/issues/281)).

### Fixed

- The bridge no longer refuses a device that is close but has to send with low power ([#265](https://github.com/shakogegia/espnow2mqtt/issues/265)).
- A device on a battery that had lost its bridge no longer stops in the middle of pairing with another one ([#265](https://github.com/shakogegia/espnow2mqtt/issues/265)).
- The bridge no longer says that a device is too far away when it is close. It now waits 4 seconds for a stronger signal before it says so ([#262](https://github.com/shakogegia/espnow2mqtt/issues/262)).
- If a device doesn't finish its pairing, the bridge no longer makes it sound as if every device had a pairing code ([#262](https://github.com/shakogegia/espnow2mqtt/issues/262)).
- The ESP-NOW page says **Not pressed yet** for a new button, in place of **Unknown** ([#262](https://github.com/shakogegia/espnow2mqtt/issues/262)).
- The update of a bridge no longer fails as damaged when a new release came out a short time before ([#250](https://github.com/shakogegia/espnow2mqtt/issues/250)).
- If a bridge on a USB cable goes back to its old firmware after an update, Home Assistant says so ([#251](https://github.com/shakogegia/espnow2mqtt/issues/251)).
- The ESP-NOW page lists a device that never sleeps as silent after 5 minutes, at the same time as its entities become unavailable ([#252](https://github.com/shakogegia/espnow2mqtt/issues/252)).

## [0.12.0] - 2026-12-26

A device that lost its power or its connection now shows as unavailable in Home Assistant. There is a ready sensor to install from the browser, and the bridge can use the color LED that many boards have.

Update the Home Assistant integration first, and then the bridge. Paired devices keep working and don't have to be paired again. A battery device with a contact needs this version only to report it faster.

### Added

- The bridge can use the [color LED](https://shakogegia.github.io/espnow2mqtt/bridge#led-of-the-bridge) that many boards with an ESP32-S3, an ESP32-C6 or an ESP32-C5 have. So these boards also blink when Wi-Fi or MQTT is missing, or when a new device can pair ([#238](https://github.com/shakogegia/espnow2mqtt/issues/238)).
- There is a [ready sensor](https://shakogegia.github.io/espnow2mqtt/sensor) to install from the browser. Connect a sensor for temperature, humidity, pressure or light, or a door contact. The firmware finds out by itself what is there, and Home Assistant shows only that. For a battery, turn on **Save battery** in Home Assistant ([#242](https://github.com/shakogegia/espnow2mqtt/issues/242)).
- Your own ESPHome devices can do the same: `optional: true` hides an entity until it has a value, and `sleep_switch` lets a switch decide if the device sleeps.
- A device that lost its power or its connection becomes unavailable in Home Assistant, with its lights, switches and other controls. A device that is always on does so after 5 minutes of silence, and one that sleeps after its expiry time. **Last seen**, the signal and **Forget device** stay. If your bridge has a name of its own, update the integration before the bridge ([#235](https://github.com/shakogegia/espnow2mqtt/issues/235)).

### Fixed

- A contact that wakes an ESPHome device with `sleep_when_delivered` reaches Home Assistant at once. It waited for the slowest sensor of the device before, and for the whole `run_duration` if one didn't answer.
- The **ESP-NOW** page offers updates for a bridge that went from a USB cable to Wi-Fi, also while its old entry is still there.

## [0.11.0] - 2026-12-26

The bridge can plug into the computer that runs Home Assistant instead of using Wi-Fi. The **ESP-NOW** page installs new firmware on a device. And devices can be humidifiers, water heaters, alarm panels, infrared remotes, sirens and more.

Update the bridge and the Home Assistant integration. Paired devices keep working and don't have to be paired again. Update the bridge before you build one of the new kinds of devices, because an older bridge can't show them.

### Added

- A device can be a [siren](https://shakogegia.github.io/espnow2mqtt/devices#sirens) or a chime, with tones, a volume and a duration. A button can ring it without Home Assistant, as a doorbell ([#150](https://github.com/shakogegia/espnow2mqtt/issues/150)).
- An ESPHome device doesn't need lists any more: with only `espnow2mqtt_device:`, everything that has a name [shows up in Home Assistant](https://shakogegia.github.io/espnow2mqtt/devices#esphome). If you use lists, ESPHome names the entities that are missing from them ([#202](https://github.com/shakogegia/espnow2mqtt/issues/202)).
- The docs say how a device can [show how full its battery is](https://shakogegia.github.io/espnow2mqtt/devices#battery-level) ([#197](https://github.com/shakogegia/espnow2mqtt/issues/197)).
- The **ESP-NOW** page and **Repairs** say so if the options of the MQTT integration keep Home Assistant from finding devices ([#206](https://github.com/shakogegia/espnow2mqtt/issues/206)).
- After pairing, the **ESP-NOW** page asks for the name of the device. This helps if you have more devices with the same firmware ([#208](https://github.com/shakogegia/espnow2mqtt/issues/208)).
- The website shows [how to start an automation with a button](https://shakogegia.github.io/espnow2mqtt/actions#button) ([#221](https://github.com/shakogegia/espnow2mqtt/issues/221)).
- A device can be a [humidifier](https://shakogegia.github.io/espnow2mqtt/devices#humidifiers) or a dehumidifier, with a target humidity and modes. Thermostats can have a target humidity too ([#151](https://github.com/shakogegia/espnow2mqtt/issues/151)).
- A device can be a water heater, with modes such as eco, the target temperature and the temperature of the water ([#153](https://github.com/shakogegia/espnow2mqtt/issues/153)).
- A device can have a [date, a time or both](https://shakogegia.github.io/espnow2mqtt/devices#dates-and-times) that you set in Home Assistant, such as the time when a pump starts ([#152](https://github.com/shakogegia/espnow2mqtt/issues/152)).
- A device can be an [infrared remote](https://shakogegia.github.io/espnow2mqtt/devices#infrared) for a television, an air conditioner or a fan. Home Assistant's integrations for these brands use it, so you need no codes. It can also hear the buttons of an old remote ([#148](https://github.com/shakogegia/espnow2mqtt/issues/148)).
- A device can be an [alarm panel](https://shakogegia.github.io/espnow2mqtt/devices#alarm-panels). It guards on its own while Home Assistant is off, and only the device knows the code ([#154](https://github.com/shakogegia/espnow2mqtt/issues/154)).
- A device can show or say [messages](https://shakogegia.github.io/espnow2mqtt/devices#messages) that an automation sends to it, such as on a display ([#155](https://github.com/shakogegia/espnow2mqtt/issues/155)).
- A tag on your keys or in your car can say if it is [home or away](https://shakogegia.github.io/espnow2mqtt/devices#presence) ([#156](https://github.com/shakogegia/espnow2mqtt/issues/156)).
- The bridge [tells devices the time](https://shakogegia.github.io/espnow2mqtt/devices#dates-and-times), so a clock or a timer needs no clock chip. The bridge gets it from the Home Assistant integration.
- An example for a [soil moisture sensor](https://github.com/shakogegia/espnow2mqtt/blob/main/examples/esphome/soil-moisture.yaml) on a battery ([#218](https://github.com/shakogegia/espnow2mqtt/issues/218)).
- An [ESPHome example](https://github.com/shakogegia/espnow2mqtt/blob/main/examples/esphome/state-display.yaml) for a display that shows states of Home Assistant ([#222](https://github.com/shakogegia/espnow2mqtt/issues/222)).
- The **ESP-NOW** page [installs new firmware on a device](https://shakogegia.github.io/espnow2mqtt/updates) from a file that you drop on it. Home Assistant can make and keep the key that signs it, so you need no command line. It needs an ESP32 with `updates` in its firmware. A device that already takes updates needs no USB for this: give Home Assistant the key that you have. The bridge needs this version ([#181](https://github.com/shakogegia/espnow2mqtt/issues/181)).
- In ESPHome, `updates` needs only the `public_key`. The product is then the name of the device, and the build is the time.
- The bridge can now plug into the computer that runs Home Assistant, instead of using Wi-Fi. [Install it from the browser](https://shakogegia.github.io/espnow2mqtt/usb), and select **Connect a USB bridge** in the ESP-NOW integration. You choose the Wi-Fi channel that its devices use, and Home Assistant sends it its updates over the cable. A bridge can change from Wi-Fi to USB and back, and keeps its devices ([#184](https://github.com/shakogegia/espnow2mqtt/issues/184)).
- ESPHome warns, and an Arduino device says in its log, if values expire before a sleeping device reports again. Set `expire_after` to at least two or three times the sleep ([#212](https://github.com/shakogegia/espnow2mqtt/issues/212)).
- An example for a [button on a battery](https://github.com/shakogegia/espnow2mqtt/blob/main/examples/esphome/button.yaml) in ESPHome ([#217](https://github.com/shakogegia/espnow2mqtt/issues/217)).
- ESPHome warns about an analog sensor on a pin that the chip can't measure while its radio is on. The page about boards [lists the pins that work](https://shakogegia.github.io/espnow2mqtt/boards#pins) ([#217](https://github.com/shakogegia/espnow2mqtt/issues/217)).

### Changed

- A battery device that wakes at regular times, such as a leak sensor, counts as silent after three missed reports, and no longer only after a week. A button still gets a week ([#205](https://github.com/shakogegia/espnow2mqtt/issues/205)).
- The install page explains how to add MQTT to Home Assistant, and so does Home Assistant when you add **ESP-NOW** without it ([#221](https://github.com/shakogegia/espnow2mqtt/issues/221)).
- The install page says that Firefox 151 or later can install the bridge too ([#221](https://github.com/shakogegia/espnow2mqtt/issues/221)).

### Fixed

- The page about Arduino named an old version of the library for PlatformIO, so new projects got 0.6 ([#188](https://github.com/shakogegia/espnow2mqtt/issues/188)).
- A door contact or a text sensor on a device that is always on no longer becomes unavailable when it stays the same for longer than `expire_after`. The device repeats its state. Install this version on the device to get this ([#190](https://github.com/shakogegia/espnow2mqtt/issues/190)).
- A new bridge can connect to an MQTT broker on another computer if Home Assistant knows it by a short name, such as `nas` ([#195](https://github.com/shakogegia/espnow2mqtt/issues/195)).
- The page also warns about a low battery if a device has a binary sensor for it. A warning goes away if new firmware no longer has a battery sensor ([#197](https://github.com/shakogegia/espnow2mqtt/issues/197)).
- The file from **Download diagnostics** still had some addresses and names in it, such as those in the activity list. They are now removed ([#189](https://github.com/shakogegia/espnow2mqtt/issues/189)).
- The first device on the [page about Arduino](https://shakogegia.github.io/espnow2mqtt/arduino) didn't compile in the Arduino IDE. It now does, it shows in the serial monitor how the pairing goes, and it can pair again. It is also in the IDE's menu, under the library's examples ([#210](https://github.com/shakogegia/espnow2mqtt/issues/210)).
- If Home Assistant loads the certificates for MQTT from files, it says that the bridge can't use them, instead of giving it a login that fails ([#224](https://github.com/shakogegia/espnow2mqtt/issues/224)).
- ESPHome uses its copy of `main` for a day, so a new install could still get old code. An ESP8266 restarted all the time again that way, with a mistake that was fixed long before. The bridge's YAML and all examples now have `refresh: 0s`. In a config that you have, add it below `source:` under `external_components`.
- An ESPHome build with PlatformIO kept the old device library after an update, until you cleaned the build files.
- A search on the **ESP-NOW** page no longer hides devices after you forgot one and the search field is gone ([#219](https://github.com/shakogegia/espnow2mqtt/issues/219)).
- `tools/ota.py` can check and remove a firmware of more than 2 MB on Mosquitto. Mosquitto holds back only 1000 messages for one reader, and dropped the rest.

## [0.10.0] - 2026-12-26

A button can control a light without Home Assistant, and a device can read NFC and RFID tags.

Update the bridge and the Home Assistant integration. The devices that you have don't need this version, and nothing has to be paired again. Update the bridge before you build one of the new kinds of devices, because an older bridge can't show them.

### Added

- A device can be a [tag reader](https://shakogegia.github.io/espnow2mqtt/devices#tags) for NFC and RFID cards. The tags show up under **Tags** in Home Assistant, where an automation can start from them ([#149](https://github.com/shakogegia/espnow2mqtt/issues/149)).
- A button can [control a light without Home Assistant](https://shakogegia.github.io/espnow2mqtt/actions#without-home-assistant), so it still works while Home Assistant restarts or the MQTT server is off. Set it up under **Direct control** on the button's page. It works for lights, switches, fans and blinds that use the same bridge as the button ([#93](https://github.com/shakogegia/espnow2mqtt/issues/93)).

### Changed

- On a wide screen, the values on the card of a bridge or a device use the whole width, and short ones such as `ESPHome 2026.12.2` stay on one line.

## [0.9.0] - 2026-12-26

The bridge's LED shows when Wi-Fi or MQTT is missing, and the **ESP-NOW** page updates the bridge and several devices at once. The page can also replace a broken bridge, and it helps if a bridge can't connect to MQTT.

Update the Home Assistant integration, and the bridge if you want its LED to show problems. The devices don't need this version, and nothing has to be paired again.

### Added

- The [LED of the bridge](https://shakogegia.github.io/espnow2mqtt/bridge#what-it-shows-by-itself) blinks fast without Wi-Fi, flashes twice again and again without MQTT, and blinks slowly while a new device can pair. Otherwise it does what its switch says. This needs an LED that you have set up, and this version on the bridge ([#25](https://github.com/shakogegia/espnow2mqtt/issues/25)).
- The **ESP-NOW** page says when there is a new version of the bridge, and installs it. If a device can't pair because it is newer than the bridge, the page points to that update. This is for a bridge that you installed from the browser ([#162](https://github.com/shakogegia/espnow2mqtt/issues/162)).
- If several devices have new firmware, the page can install all of them. The bridge still updates one at a time ([#92](https://github.com/shakogegia/espnow2mqtt/issues/92)).
- A new bridge can take over the devices of a broken one with **Replace** on the **ESP-NOW** page. Until now, that needed an action in the developer tools if you have several bridges, or if the old one was still on when the new one came ([#165](https://github.com/shakogegia/espnow2mqtt/issues/165)).
- The **ESP-NOW** page says when Home Assistant has found a new bridge that you haven't added yet, and leads you there ([#171](https://github.com/shakogegia/espnow2mqtt/issues/171)).
- If a bridge has power and Wi-Fi but can't connect to MQTT, the page says so and can give it Home Assistant's login again. This helps after you change the password or the address of your MQTT broker. It works for a bridge that you installed from the browser ([#171](https://github.com/shakogegia/espnow2mqtt/issues/171)).

### Changed

- If no device asks to pair, the page says what to check and links to the help. The message about a silent device says what to do if you no longer use it.

## [0.8.3] - 2026-12-25

Fixes for devices that you move to a battery, and for the **ESP-NOW** page after an update.

Update the bridge and the Home Assistant integration. The devices don't need this version.

### Fixed

- A device that got a firmware for a battery, after one that is always on, still counted as always on until the bridge restarted. If it had no expiry time, Home Assistant said that it stopped reporting after 10 minutes. The bridge needs this version for that.
- The **ESP-NOW** page still loads if you go back from a newer version of the integration to this one. And a tab that stays open while you update the integration no longer turns blank.
- The docs said that a reset makes an ESP8266 on a battery look for a bridge. A sleeping one takes a reset for a normal wake, so its power has to go off and on.

## [0.8.2] - 2026-12-25

You can change the pin of the bridge's LED again, and check for a new version of the bridge with a button.

Update the bridge and the Home Assistant integration. The bridge keeps the pin of its LED. The devices don't need this version.

### Added

- A bridge that you installed from the browser has a **Check for updates** button on its page in Home Assistant. Otherwise the bridge looks for a new version only when it starts and every 6 hours. With an older bridge, you can [check from Home Assistant's own list of updates](https://shakogegia.github.io/espnow2mqtt/flash#updates) ([#141](https://github.com/shakogegia/espnow2mqtt/issues/141)).

### Changed

- The pin of the bridge's LED is now behind the pencil on the bridge's card, because you set it only once. The LED icon is gone from the card. Instead of **Reversed**, the page asks if the LED is off after it blinked, so the switch can't be the wrong way round. The page and the docs also say that this is the LED that is built into the board, that you don't connect anything, and where to find its number.

### Fixed

- The bridge refused to save the pin of its LED a second time, such as to turn the switch around, and said that its flash memory needs the pin. The bridge needs this version for that. Until then, remove the pin, restart the bridge and enter the pin again.

## [0.8.1] - 2026-12-25

The ESP-NOW page shows which version of espnow2mqtt each device has, and the bridge counts lost packets correctly after a restart.

Update the bridge and the Home Assistant integration. A device needs this version only to show its version.

### Added

- A device's page shows which version of espnow2mqtt the device has. A device says it once it has firmware with this version, and until then the page shows **Unknown**.

### Changed

- The firmware version of a device from ESPHome is now `ESPHome 2026.12.2` instead of only the number, so that nobody takes it for that of espnow2mqtt.

### Fixed

- After a restart or a swap of the bridge, **Packet loss** no longer starts high. The bridge counted packets as lost that a device had sent while no bridge was listening.

## [0.8.0] - 2026-12-25

A bridge that was installed from the browser can switch the LED on its board too.

Update the bridge and the Home Assistant integration. The devices don't need this version.

### Added

- A bridge that you installed from the browser can have the **LED** switch too. Click the LED icon on the **ESP-NOW** page and enter the pin of the [LED on its board](https://shakogegia.github.io/espnow2mqtt/boards#led-of-the-bridge). The LED blinks three times, and the bridge saves the pin. The bridge and the integration both need this version ([#131](https://github.com/shakogegia/espnow2mqtt/issues/131)).

### Fixed

- ESPHome's dashboard showed `No boards in the catalog match "${chip}"` or `"${board}"` for the bridge's YAML and the examples, although they worked. The chip is now directly in `variant:` under `esp32:`, and an ESP8266's board in `board:` under `esp8266:`. In a config that you have, you can do the same or ignore the message.

## [0.7.0] - 2026-12-25

A new bridge joins the Wi-Fi if you type a password with a `/` in the browser installer. The bridge can also switch the LED on its board.

Update the Home Assistant integration. The bridge needs this version only for the LED, and the devices don't need it.

### Added

- The device library is [in the PlatformIO registry](https://registry.platformio.org/libraries/shakogegia/espnow2mqtt), from 0.6.0 on: `lib_deps = shakogegia/espnow2mqtt` ([#14](https://github.com/shakogegia/espnow2mqtt/issues/14)).
- The bridge can have an **LED** switch in Home Assistant for the LED on its board. Give it the pin with [`led_pin`](https://shakogegia.github.io/espnow2mqtt/boards#led-of-the-bridge) in the bridge's YAML ([#126](https://github.com/shakogegia/espnow2mqtt/issues/126)).

### Changed

- When a device loses packets in spite of a good signal, the **ESP-NOW** page says what can help: newer firmware on an ESP8266, or another Wi-Fi channel.
- The install page shows the Wi-Fi password while you type it, and says if the router refuses it. Before, it only said that the board can't connect ([#98](https://github.com/shakogegia/espnow2mqtt/issues/98)).

### Fixed

- The installer in the browser lost each `/` of a Wi-Fi password that you typed, so the bridge couldn't join. A password that you pasted was complete ([#98](https://github.com/shakogegia/espnow2mqtt/issues/98)).
- Adding a bridge under **ESP-NOW** no longer fails if ESPHome had discovered the same board before, with a firmware from your own YAML. Before, it helped to restart Home Assistant.

## [0.6.0] - 2026-12-25

Fixes for devices on an ESP8266, and Home Assistant now tells you when a device needs attention.

Update the bridge, the Home Assistant integration and every ESP8266. Other devices keep working as they are.

On some boards, a bridge installed from the browser still can't join the Wi-Fi ([#98](https://github.com/shakogegia/espnow2mqtt/issues/98)). Until that is solved, [install it with ESPHome](https://shakogegia.github.io/espnow2mqtt/install) there.

### Added

- Home Assistant shows a silent device, a low battery and an offline bridge under **Settings > Repairs**, so you notice them without opening the page. You can turn this off in the settings of the integration ([#91](https://github.com/shakogegia/espnow2mqtt/issues/91)).
- With many devices, the **ESP-NOW** page can sort them on a phone too ([#95](https://github.com/shakogegia/espnow2mqtt/issues/95)).
- The page notices within 10 minutes when a device that never sleeps is gone, and not only after 7 days. This needs the new version on the bridge ([#94](https://github.com/shakogegia/espnow2mqtt/issues/94)).
- [Recent activity](https://shakogegia.github.io/espnow2mqtt/home-assistant#recent-activity) lists when a switch, a light or another control changes, and when an on/off sensor does, such as a door. One that changes all the time counts on in one line ([#116](https://github.com/shakogegia/espnow2mqtt/issues/116)).
- The browser installer has the test device for the ESP8266, such as a NodeMCU, a D1 mini or an ESP-01. If you try to install the bridge on one, it says that the bridge needs an ESP32.

### Changed

- A device's page starts with a card like that of the bridge, with **Rename**, **Open in Home Assistant** and **Forget** as icons in its corner.
- The bridge's log says once why it ignores the frames of a device, and then at most once a minute with their number. Before, every frame got its own line.

### Fixed

- Home Assistant shows a sensor with the decimals that the device gives it, such as 3.28 V instead of 3 V. ESPHome devices take them from `accuracy_decimals`, and in Arduino you set `.decimals`. The bridge and the device both need this version ([#113](https://github.com/shakogegia/espnow2mqtt/issues/113)).
- Home Assistant can add a bridge again after you install it from the browser on a board that it already knows. Before, that failed if ESPHome's integration still had the board's old key, or if you had ignored the board there ([#118](https://github.com/shakogegia/espnow2mqtt/issues/118)).
- An ESP8266 next to its bridge showed about half of its packets as lost, and needed a second try for each one. A frame that an ESP8266 sends to one address never reaches an ESP32 that has joined a router, so it now always broadcasts. Install the new firmware on the ESP8266, the bridge can stay as it is ([#112](https://github.com/shakogegia/espnow2mqtt/issues/112)).
- The **ESP-NOW** page no longer tells you to move a device closer when it loses packets in spite of a good signal.
- A device on an ESP8266 restarted all the time, with "Stack smashing detected" in its log, because its start needed more stack than the chip has ([#17](https://github.com/shakogegia/espnow2mqtt/issues/17)).

## [0.5.0] - 2026-12-25

Security fixes from a review of the project by itself. **Update the bridge and the Home Assistant integration soon**, above all if a device opens a door. Nobody outside the project has reviewed the security design.

Paired devices stay paired and need no new firmware.

### Security

- The bridge doesn't use button presses, actions and the states of doors and switches that arrive late. The device has to confirm them first, which it does by itself in milliseconds.
- The bridge refuses to pair a device under the address of one that it has. Press **Forget device** first if yours lost its key.
- A command for a device that is always on is dropped after a minute if the device doesn't get it.
- The ESP-NOW page asks again for permissions if a device has got a new key.
- ESPHome and the device library warn about a lock, a garage door or a gate without a pairing code, and the lock example has one.
- The names of devices are plain text in notifications.

### Changed

- `boots` in the bridge's health message counts only starts.

## [0.4.2] - 2026-12-25

A fix for bridges that can't join the Wi-Fi after an installation from the browser.

### Added

- The bridge's log says why it couldn't join the Wi-Fi, also after a restart.

### Changed

- New icon for the project, the same in Home Assistant, on the website and in the README.
- Without devices, the **ESP-NOW** page offers **Pair new device** in the middle, and links to the test device that you can install from the browser. Before, the button was only in the lower right corner.

### Fixed

- After the install page, the bridge gave up on the Wi-Fi after two attempts. It now keeps trying for the 30 seconds that the page waits, at full and at low power in turn ([#98](https://github.com/shakogegia/espnow2mqtt/issues/98)).
- A new board also tries low power when it doesn't find the router.
- **Set up a bridge** on the **ESP-NOW** page opens the browser installer instead of the hardware test.
- Home Assistant's Marketplace and HACS offer a version, such as 0.5.0, instead of the last commit. Releases are no longer marked as pre-releases, which both skip ([#106](https://github.com/shakogegia/espnow2mqtt/issues/106)).

## [0.4.1] - 2026-12-25

The bridge can join the Wi-Fi on boards that fail at full power.

Update the bridge and, if you use it, the Home Assistant integration. Devices that are paired already keep working as they are.

### Added

- The **ESP-NOW** page lists [what needs attention](https://shakogegia.github.io/espnow2mqtt/home-assistant#what-needs-attention): devices that stopped reporting, low batteries, lost packets and failed updates, each with what to do about it ([#90](https://github.com/shakogegia/espnow2mqtt/issues/90)).
- **Connections** on the page shows which devices reach the bridge directly and which through a relay.
- **Recent activity** says when a device stops reporting and when it is back, when a battery is low, and how an update ended. It can show only the problems, and it survives a restart of Home Assistant.
- The bridge's diagnostics message has the address of the relay besides its name, so the page can tell two relays with the same name apart.

### Fixed

- A bridge on a board such as the ESP32-C3 SuperMini, which can fail to join the Wi-Fi at full power, now tries low power by itself and remembers it. The install page said "Unable to connect".
- A bridge that got its Wi-Fi from the install page no longer misses packets until its first restart, because Wi-Fi power save was still on.
- For a device behind a relay, the page showed the relay's signal as if it were the device's.
- The printable case prints cleanly with a 0.4 mm nozzle. The name on the bottom was too fine and is gone, and the ring around the light is wider ([#84](https://github.com/shakogegia/espnow2mqtt/issues/84)).

## [0.4.0] - 2026-12-25

Devices can be lights, covers, locks, thermostats and more, and relays extend the range.

Update the bridge before the devices. Devices that are paired already keep working as they are.

### Added

- Lights, covers, valves, locks, fans, thermostats and texts, each with what Home Assistant can show and control: brightness, color, white, effects and transitions, position and tilt, speed and presets, modes and target temperatures. They work in ESPHome and in Arduino. See [What a device can be](https://shakogegia.github.io/espnow2mqtt/devices#what-a-device-can-be) ([#76](https://github.com/shakogegia/espnow2mqtt/issues/76)).
- Ready-made examples: a motion sensor, a leak sensor, a temperature and humidity sensor, a light, a blind, a lock, a fan and a thermostat.
- A device on mains power can be a relay for devices that are too far from the bridge: `relay: true` in ESPHome, `.relay = true` in Arduino. Devices that are already in use work through it without new firmware. Pairing still needs the bridge itself ([#73](https://github.com/shakogegia/espnow2mqtt/issues/73)).
- Each device has a sensor **Connected through**, which shows its relay.
- A [case for the bridge](https://shakogegia.github.io/espnow2mqtt/enclosure) that you can 3D print, with files for five common boards and settings for any other ([#79](https://github.com/shakogegia/espnow2mqtt/issues/79)).

### Fixed

- A device that was paired with one bridge and then with a second one now works fully on the second. Before, that bridge didn't count it, offered it no updates and could delete it to make room ([#74](https://github.com/shakogegia/espnow2mqtt/issues/74)).
- After a wrong pairing code, the **ESP-NOW** page said that no device had asked to pair. Now it names the device and mentions the code.
- On the **ESP-NOW** page, an answer that comes late no longer closes a dialog that you opened in the meantime.
- Removing a device from Home Assistant without its bridge no longer leaves messages of that device on the MQTT server.
- A setting that waits for a sleeping device is no longer lost when the bridge restarts ([#71](https://github.com/shakogegia/espnow2mqtt/issues/71)).

## [0.3.1] - 2026-12-23

Fixes for the bridge and the Home Assistant integration. Update both.

### Added

- If a device can't pair because its version of espnow2mqtt doesn't fit the bridge's, **Last pairing result** and the **ESP-NOW** page say so ([#68](https://github.com/shakogegia/espnow2mqtt/issues/68)).
- ESPHome warns about a pairing code with fewer than 16 characters.

### Fixed

- A slow or broken MQTT connection no longer repeats a button press or an action, and no longer brings an old value back ([#65](https://github.com/shakogegia/espnow2mqtt/issues/65)).
- A device that may run an action without an entity could name other entities in the data of the call, for example with `scene.apply`. The integration now refuses that, as the blueprint did already.
- The notification about a device that asks for permission came back with its next report after you dismissed it. Now it comes back only when the requests change.

## [0.3.0] - 2026-12-23

A broken bridge can be replaced without pairing again, several bridges can work side by side, and devices get updates over ESP-NOW.

Older devices keep working with the new bridge. Update the bridge first, because the new features of a device need it.

### Added

- An encrypted backup of the bridge's keys on the MQTT server. A new board with the same `backup_key` takes over from a dead one, and no device has to be paired again ([#6](https://github.com/shakogegia/espnow2mqtt/issues/6)).
- The Home Assistant integration makes this key and gives it to a bridge that was installed from the browser, so replacing one needs no YAML. The **ESP-NOW** page shows the key and takes the one of an earlier Home Assistant.
- Support for the ESP32-S31.
- ESP8266 boards, such as the NodeMCU and the D1 mini, can be devices, in ESPHome and in Arduino. The bridge still needs an ESP32 ([#17](https://github.com/shakogegia/espnow2mqtt/issues/17)).
- The blueprint can run actions without an entity, such as `script.good_night`, if you list them ([#7](https://github.com/shakogegia/espnow2mqtt/issues/7)).
- Several pins can wake a sleeping device, and `woke_on()` tells which one did. The new example `remote` is a remote control with four buttons ([#8](https://github.com/shakogegia/espnow2mqtt/issues/8)).
- Devices can get new firmware through the bridge. You sign it with `tools/ota.py`, and Home Assistant offers it as an update. The **ESP-NOW** page shows them and their progress. See [Update a device](https://shakogegia.github.io/espnow2mqtt/updates) ([#9](https://github.com/shakogegia/espnow2mqtt/issues/9)).
- Several bridges can share one MQTT server. A second bridge finds a free name by itself, and a device belongs to the bridge that paired it last. You can rename them on the **ESP-NOW** page ([#10](https://github.com/shakogegia/espnow2mqtt/issues/10)).
- The bridge publishes its version, uptime, signal strength and free memory every minute.

### Changed

- `Sleep::pin` is now the list `Sleep::pins`.
- `birth_message`, `will_message` and `shutdown_message` under `mqtt:` are no longer needed in the bridge's YAML, and what you set there has no effect. The component sets them.

## [0.2.0] - 2026-12-23

The bridge can now be installed from a web page, and Home Assistant gets an ESP-NOW page.

### Added

- [Install the bridge from the browser](https://shakogegia.github.io/espnow2mqtt/flash), on an ESP32, S2, S3, C2, C3, C5, C6 or C61. It asks for the Wi-Fi, and needs no ESPHome and no compiler.
- An **ESP-NOW** page in Home Assistant, from the new integration that HACS can install from this repo. It pairs, shows, renames and forgets devices, and asks before a device may run an action or read a state.
- The integration sets up a bridge that was installed from the browser and gives it the MQTT login. Without the integration, the action `connect_mqtt` does that.
- Such a bridge offers its updates in Home Assistant.
- A test device to install from the same page. It needs only a second board, and shows that pairing, values, commands and events work.
- Ready-made firmware in each release, with a list of its parts and their source code.
- The bridge publishes the Home Assistant states that a device asks for to `espnow2mqtt/<mac>/watch`.

### Changed

- After **Forget device**, a device looks for a bridge again by itself. A device on a battery does so after a reset. It needs the new version on the bridge and the device.

## [0.1.0] - 2026-12-23

The first version.

### Added

- The bridge, as an ESPHome external component for any ESP32 with Wi-Fi. It connects ESP-NOW devices to an MQTT broker, and Home Assistant finds them by itself.
- A device component for ESPHome, and a device library for Arduino and ESP-IDF.
- Pairing with **Pair new devices** and an optional pairing code, and a **Forget device** button for each device.
- Encrypted and signed packets, with replays refused.
- Commands to sleeping devices. Old commands expire.
- Home Assistant states for devices, from a cache on the bridge.
- Home Assistant actions from devices, with a blueprint that lists what each device may do.
- Signal strength, packet loss and last seen for each device.

### Known problems

- A broker can have only one bridge ([#10](https://github.com/shakogegia/espnow2mqtt/issues/10)).
- If the bridge breaks, every device has to be paired again ([#6](https://github.com/shakogegia/espnow2mqtt/issues/6)).

[Unreleased]: https://github.com/shakogegia/espnow2mqtt/compare/v0.49.1...HEAD
[0.49.1]: https://github.com/shakogegia/espnow2mqtt/compare/v0.49.0...v0.49.1
[0.49.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.48.1...v0.49.0
[0.48.1]: https://github.com/shakogegia/espnow2mqtt/compare/v0.48.0...v0.48.1
[0.48.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.47.2...v0.48.0
[0.47.2]: https://github.com/shakogegia/espnow2mqtt/compare/v0.47.1...v0.47.2
[0.47.1]: https://github.com/shakogegia/espnow2mqtt/compare/v0.47.0...v0.47.1
[0.47.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.46.0...v0.47.0
[0.46.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.45.0...v0.46.0
[0.45.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.44.0...v0.45.0
[0.44.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.43.1...v0.44.0
[0.43.1]: https://github.com/shakogegia/espnow2mqtt/compare/v0.43.0...v0.43.1
[0.43.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.42.0...v0.43.0
[0.42.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.41.0...v0.42.0
[0.41.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.40.0...v0.41.0
[0.40.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.39.0...v0.40.0
[0.39.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.38.0...v0.39.0
[0.38.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.37.0...v0.38.0
[0.37.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.36.0...v0.37.0
[0.36.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.35.0...v0.36.0
[0.35.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.34.0...v0.35.0
[0.34.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.33.0...v0.34.0
[0.33.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.32.0...v0.33.0
[0.32.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.31.0...v0.32.0
[0.31.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.30.0...v0.31.0
[0.30.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.29.0...v0.30.0
[0.29.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.28.1...v0.29.0
[0.28.1]: https://github.com/shakogegia/espnow2mqtt/compare/v0.28.0...v0.28.1
[0.28.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.27.0...v0.28.0
[0.27.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.26.0...v0.27.0
[0.26.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.25.0...v0.26.0
[0.25.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.24.0...v0.25.0
[0.24.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.23.1...v0.24.0
[0.23.1]: https://github.com/shakogegia/espnow2mqtt/compare/v0.23.0...v0.23.1
[0.23.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.22.0...v0.23.0
[0.22.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.21.0...v0.22.0
[0.21.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.20.0...v0.21.0
[0.20.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.19.0...v0.20.0
[0.19.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.18.0...v0.19.0
[0.18.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.17.0...v0.18.0
[0.17.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.16.0...v0.17.0
[0.16.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.15.0...v0.16.0
[0.15.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.14.0...v0.15.0
[0.14.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.13.0...v0.14.0
[0.13.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.12.0...v0.13.0
[0.12.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.11.0...v0.12.0
[0.11.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.10.0...v0.11.0
[0.10.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.9.0...v0.10.0
[0.9.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.8.3...v0.9.0
[0.8.3]: https://github.com/shakogegia/espnow2mqtt/compare/v0.8.2...v0.8.3
[0.8.2]: https://github.com/shakogegia/espnow2mqtt/compare/v0.8.1...v0.8.2
[0.8.1]: https://github.com/shakogegia/espnow2mqtt/compare/v0.8.0...v0.8.1
[0.8.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.7.0...v0.8.0
[0.7.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.6.0...v0.7.0
[0.6.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.5.0...v0.6.0
[0.5.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.4.2...v0.5.0
[0.4.2]: https://github.com/shakogegia/espnow2mqtt/compare/v0.4.1...v0.4.2
[0.4.1]: https://github.com/shakogegia/espnow2mqtt/compare/v0.4.0...v0.4.1
[0.4.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.3.1...v0.4.0
[0.3.1]: https://github.com/shakogegia/espnow2mqtt/compare/v0.3.0...v0.3.1
[0.3.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.2.0...v0.3.0
[0.2.0]: https://github.com/shakogegia/espnow2mqtt/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/shakogegia/espnow2mqtt/releases/tag/v0.1.0
