# Home Assistant

Your devices appear in Home Assistant through its MQTT integration. This project also has its own integration, which adds an **ESP-NOW** page to the sidebar. There you can:

- pair, rename and forget devices, and rename bridges
- see the signal, packet loss, battery and last contact of each device
- see [what needs attention](#what-needs-attention), and which device connects through which relay
- look up [what happened](#recent-activity)
- [allow a device to run an action or read a state](actions.md)
- let a button or a sensor [control a light without Home Assistant](actions.md#without-home-assistant)
- get a switch for the [LED that is built into the bridge's board](bridge.md#led-of-the-bridge)
- install new firmware on the bridge, and [on a device from a file](updates.md)

It also shows the pictures of a [camera](devices.md#cameras), which MQTT alone can't do.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-dark.webp">
  <img width="480" src="./images/page-light.webp" alt="The ESP-NOW page in Home Assistant. It shows a device with a low battery, the bridge, and five devices with their signal, packet loss and battery.">
</picture>

_The pictures show a simulated bridge and made-up devices._

## Install the integration

You need Home Assistant 2026.10 or later, and the MQTT integration connected to the same broker as the bridge.

**Home Assistant 2026.11 or later**

1. Open **Settings > Marketplace** and select **Add from link** in the upper right corner.
2. Enter `shakogegia/espnow2mqtt` and select **Add**. If you haven't connected a GitHub account yet, the Marketplace asks for one.
3. Open **ESP-NOW (espnow2mqtt)** in the list and select **Install**. Restart Home Assistant if it asks.

**With HACS**

1. In HACS, open the menu with the three dots and select **Custom repositories**.
2. Enter `shakogegia/espnow2mqtt`, choose the type **Integration** and add it.
3. Download **ESP-NOW (espnow2mqtt)** and restart Home Assistant.

Then open **Settings > Devices & services**. If the bridge runs, **ESP-NOW** is listed as discovered. Add it. If it isn't listed, select **Add integration** and search for ESP-NOW.

### MQTT or ESPHome?

The bridge always needs MQTT. All your devices reach Home Assistant through it. The ESPHome integration can't replace it, because it shows only the bridge and not your devices.

The bridge can still be listed as discovered under **ESPHome**. What to do there depends on how you installed it:

- **From the browser:** leave it. Adding **ESP-NOW** adds it for you, and updates and backups need it.
- **Built in ESPHome:** select **Ignore**. ESPHome already updates this bridge, and its settings are in your YAML.

## What needs attention

The page lists each device that has a problem, and what you can do about it:

| Problem | When it is listed |
|---|---|
| No report | The device is silent for longer than its `expire_after`, or for 5 minutes if it never sleeps. Without an `expire_after`: three missed reports for a device that wakes at regular times, and 7 days for the others, such as a button |
| Low battery | Below 15% |
| Lost packets | 20% or more |
| Failed update | Until the update works |

A device isn't listed as silent while its bridge is offline, because then nobody can hear it.

**Settings > Repairs** shows the lasting problems too, so you notice them without opening the page: a device that has been silent for an hour longer than in the table, a low battery, and a bridge that has been offline for an hour. If a relay is silent, it shows only the relay and not the devices behind it. Each message goes away by itself when the problem is solved. To turn this off, open **Settings > Devices & services > ESP-NOW**, select the settings of the integration and turn off **Show problems under Repairs**.

If a device uses a [relay](range.md), or you have several bridges, **Connections** above the devices shows who connects through whom. Bridges older than 0.6.0 show less here, so [update yours](bridge.md#updates).

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-connections-dark.webp">
  <img width="420" src="./images/page-connections-light.webp" alt="The connections: four devices reach the bridge directly, and the garden sensor reaches it through the desk panel.">
</picture>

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

The list survives a restart of Home Assistant. It keeps the last 100 changes, the last 100 buttons, tags and actions, and the last 100 of the rest.
