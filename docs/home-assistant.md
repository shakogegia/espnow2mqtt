# The ESP-NOW page

Your devices appear in Home Assistant through its MQTT integration. This project's own integration adds an **ESP-NOW** page to the sidebar. If you don't have it yet, [install it](integration.md). On the page you can:

- pair and forget devices, and give each device and bridge a name and an area
- [make the config of a new device](esphome.md#first-device) in ESPHome
- see the signal, packet loss, battery and last contact of each device
- [find a good place](range.md#place) for a device, with its signal live
- [choose how a device connects](relay.md#choose), straight to the bridge or through a relay
- let a device [show which one it is](esphome.md#identify), such as with a blinking LED
- see [what needs attention](#what-needs-attention), and which device connects through which relay
- look up [what happened](#recent-activity)
- read [the log of a device](#log) without a cable, and [its warnings](#warnings)
- [allow a device to run an action or read a state](device-actions.md)
- let a button or a sensor [control a light without Home Assistant](direct-control.md)
- get a switch for the [LED that is built into the bridge's board](led.md)
- install new firmware on the bridge, and [on a device](updates.md) from ESPHome or a file
- change [the settings of the bridge](bridge.md#settings), and [replace its board](backup.md#replace-a-broken-bridge)

It also shows the pictures of a [camera](types.md#cameras), which MQTT alone can't do.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-dark.webp">
  <img width="480" src="./images/page-light.webp" alt="The ESP-NOW page in Home Assistant. It shows a device with a low battery, the bridge, and five devices with their signal, packet loss and battery.">
</picture>

_The pictures show a simulated bridge and made-up devices._

## What needs attention

The page lists each device that has a problem, and what you can do about it:

| Problem | When it is listed |
|---|---|
| No report | The device is silent for longer than its `expire_after`, or for 5 minutes if it never sleeps. Without an `expire_after`: three missed reports for a device that wakes at regular times, and 7 days for the others, such as a button |
| Low battery | Below 15% |
| Lost packets | 30% or more for at least half an hour. A weak signal alone is no problem, because each packet is sent up to four times |
| Failed update | Until the update works |
| Starts again and again | The device crashed, hung or lost its voltage three times or more, with less than an hour between two of them. An hour after the last time, it is no longer listed. [What to do](troubleshooting.md#restarts) |

A device isn't listed as silent while its bridge is offline, because then nobody can hear it. If a relay is silent, the page lists only the relay and not the silent devices behind it.

**Settings > Repairs** shows the lasting problems too, so you notice them without opening the page: a device that has been silent for an hour longer than in the table, a low battery, and a bridge that has been offline for an hour. If a relay is silent, it shows only the relay and not the devices behind it. Each message goes away by itself when the problem is solved. To turn this off, open **Settings > Devices & services > ESP-NOW**, select the settings of the integration and turn off **Show problems under Repairs**.

If a device uses a [relay](relay.md), or you have several bridges, **Connections** above the devices sorts them by the way of their latest packet: straight to the bridge, or through which relay. On a device's page, you can [choose its way](relay.md#choose). Bridges older than 0.6.0 show less here, so [update yours](bridge.md#updates).

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-connections-dark.webp">
  <img width="420" src="./images/page-connections-light.webp" alt="The connections: four devices reach the bridge directly, and the garden sensor reaches it through the desk panel.">
</picture>

## From Home Assistant's own pages

The bridge and each device also have a page under **Settings > Devices & services > MQTT**, with their values and a few controls. Settings such as the bridge's channel, its backup key and the pin of its LED are only on the **ESP-NOW** page. **Visit** under **Device info** takes you there.

## Versions of a device

A device's page shows two versions:

- **Firmware** is the version of what you installed: the `project` version of your YAML or else that of ESPHome, or the `sw_version` of your Arduino sketch.
- **espnow2mqtt** is the version of this project in that firmware. It is **Unknown** if the firmware is so old that it doesn't say it. Install the device again to see it.

## Recent activity

The page lists what happened: buttons, scanned tags, actions, controls and on/off sensors that changed, and what goes wrong or right with a device or the bridge. A device's own page has only its own list.

- A control is a switch, a light, a cover, a number and so on. For one with several values, such as a light, only its state counts, not its brightness.
- For motion, sound and vibration, only the start is listed.
- If the same control or sensor changes more than 3 times in an hour, its last line counts on.
- A scanned tag is listed without its id. Home Assistant shows it under **Settings**, **Tags**.
- Readings such as a temperature or a voltage are not listed. Home Assistant's own history has them.
- A device says why it started: it got power, somebody reset it, it restarted itself, or it [crashed, hung or lost voltage](troubleshooting.md#restarts). A wake from sleep is not a start, and a device that sleeps says only what went wrong. If it starts again for the same reason within an hour, its line counts on. This needs a bridge and a device with code from version 0.34.0 or later.
- If a device wrote warnings or errors to its log, the list says so once and leads to the device. [Its page has the lines](#warnings).

The list survives a restart of Home Assistant. It keeps the last 100 changes, the last 100 buttons, tags and actions, the last 100 lines of logs, and the last 100 of the rest.

## Warnings of a device {#warnings}

A device sends the warnings and errors of its log, such as a sensor that doesn't answer. Its page lists them under **Warnings in its log**, as the device wrote them. Before version 0.41.0, they are in the activity.

A device says the same line again after an hour at the earliest, and one that sleeps only after a wake without it. The same line within a day counts on. This needs a bridge and a device with code from version 0.34.0 or later. [ESPHome devices](esphome.md) do it by themselves, and an [Arduino sketch](arduino.md#warnings) calls `device.warn()`.

## The log of a device {#log}

The page of a device that is always on can show its log as it is written, so you don't need a cable to see what the device does. The device needs `live_log: true` [in its YAML](esphome.md) or [in its sketch](arduino.md#warnings), and code from version 0.34.0 or later, as the bridge does.

**Show the log** turns on the switch **Live log** of the device. From then on, the lines arrive within about a second. Each line is cut after 120 characters, and a line such as `5 lines left out` stands where the device wrote faster than it can send. **Stop** turns the switch off, and the device also does that by itself after 10 minutes. The lines stay on the page until Home Assistant restarts.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-log-dark.webp">
  <img width="480" src="./images/page-log-light.webp" alt="The log of a device on its page: a line about its start, a value that a sensor sends, a warning that a sensor doesn't answer, and an error of a display.">
</picture>

The lines pass through your MQTT broker like the values of the device. Whoever can read the broker can read them while the switch is on.

A device that sleeps has no live log. It sends only [the warnings and errors of its log](#warnings).
