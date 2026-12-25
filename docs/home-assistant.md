# Home Assistant

The bridge and its devices appear in Home Assistant through the MQTT integration, without anything else. This project also has its own integration, which adds an **ESP-NOW** page to the sidebar. There you can:

- pair, rename and forget devices, and rename bridges
- see the signal, packet loss, battery and last contact of each device
- see [what needs attention](#what-needs-attention), and which device connects through which relay
- look up what happened, also before a restart of Home Assistant
- allow a device to run an action or read a state
- get a switch for the [LED that is built into the bridge's board](boards.md#led-of-the-bridge)
- install new firmware on the bridge, and on [one device or all of them](updates.md)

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
| No report | The device is silent for longer than its `expire_after`. Without one: 10 minutes for a device that never sleeps, and 7 days for one that does |
| Low battery | Below 15% |
| Lost packets | 20% or more |
| Failed update | Until the update works |

A device isn't listed as silent while its bridge is offline, because then nobody can hear it.

**Settings > Repairs** shows the lasting problems too, so you notice them without opening the page: a device that has been silent for an hour longer than in the table, a low battery, and a bridge that has been offline for an hour. If a relay is silent, it shows only the relay and not the devices behind it. Each message goes away by itself when the problem is solved. To turn this off, open **Settings > Devices & services > ESP-NOW**, select the settings of the integration and turn off **Show problems under Repairs**.

If a device uses a [relay](devices.md#extend-the-range), or you have several bridges, **Connections** above the devices shows who connects through whom. Version 0.4.0 of the bridge tells only the name of a relay, so two relays with the same name need a newer bridge. A bridge up to version 0.5.0 doesn't tell which devices never sleep, so there only relays have the limit of 10 minutes.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-connections-dark.webp">
  <img width="420" src="./images/page-connections-light.webp" alt="The connections: four devices reach the bridge directly, and the garden sensor reaches it through the desk panel.">
</picture>

## Versions of a device

A device's page shows two versions:

- **Firmware** is the version of what you installed: the `project` version of your YAML or else that of ESPHome, or the `sw_version` of your Arduino sketch.
- **espnow2mqtt** is the version of this project in that firmware. It is **Unknown** if the firmware is so old that it doesn't say it. Install the device again to see it.

## Recent activity

The page lists what happened: buttons, actions, controls and on/off sensors that changed, and what goes wrong or right with a device or the bridge. A device's own page has only its own list.

- A control is a switch, a light, a cover, a number and so on. For one with several values, such as a light, only its state counts, not its brightness.
- For motion, sound and vibration, only the start is listed.
- If the same control or sensor changes more than 3 times in an hour, its last line counts on.
- Readings such as a temperature or a voltage are not listed. Home Assistant's own history has them.

The list survives a restart of Home Assistant. It keeps the last 100 changes, the last 100 buttons and actions, and the last 100 of the rest.

## Let devices run actions and read states

A device can ask to run an action, such as `light.toggle` on `light.desk`, or to read the state of an entity. The first time, the ESP-NOW page and a notification ask if you allow it. Nothing happens until you do.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-permission-dark.webp">
  <img width="420" src="./images/page-permission-light.webp" alt="The page asks if the desk panel may read light.desk and sun.sun, with a button to allow each and one to refuse it.">
</picture>

- For an action, your answer counts only for that device, that action and that entity. You can change it on the device's page.
- A state that you share goes to the MQTT server. From then on, your other paired devices can read it too if they ask for it.
- If something else pairs under the address of a device, its answers are gone, and Home Assistant asks again.
- An action that you allow runs the next time the device asks for it.
- For an action without an entity, such as `script.good_night`, the device chooses the details. Allow only actions that can do no harm with any details. Details that name entities, devices or areas are refused.
- **Forget device** removes the answers too.

Think twice about locks, alarms and garage doors. A stolen device could use them.

## Backup of the bridge

The bridge keeps an encrypted backup of its devices on the MQTT broker. If it breaks, [a new one takes over](troubleshooting.md#replace-a-broken-bridge), and you don't have to pair the devices again.

For a bridge that you installed from the browser, there is nothing to set up. Home Assistant makes the key and keeps it in its own backups. The bridge needs version 0.3.0 or later. The ESP-NOW page shows how many devices are saved. With **Backup key** you can copy the key, in case you ever start over without a backup of Home Assistant.

A bridge from your own YAML has the [key in its secrets](install.md#back-up-the-bridge-s-keys).

## Without the integration

You can do the same with a blueprint and some YAML.

### Run actions with the blueprint

1. [Import the blueprint](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fgithub.com%2Fshakogegia%2Fespnow2mqtt%2Fblob%2Fmain%2Fhome-assistant%2Fblueprints%2Fautomation%2Fespnow2mqtt%2Fdevice_actions.yaml) into Home Assistant.
2. Create one automation from the blueprint for each device.
3. Enter the device's MAC address as 12 lowercase hex digits, such as `246f28a1b2c3`. **Last pairing result** on the bridge's page shows it in this form after you pair the device.
4. List the allowed actions and pick the allowed entities.
5. For an action without an entity, such as `script.good_night`, use the second list, **Allowed actions without an entity**. The device chooses the data for it, so list only actions that can do no harm with any data. Data that names entities, devices or areas is refused.

If you also have the integration, the automation decides for that device, and the ESP-NOW page doesn't ask.

If you imported the blueprint before this list existed, import it again.

The automation refuses everything that isn't listed. Leave out locks, alarms and garage doors. A stolen device could use them.

### Share states with mqtt_statestream

Devices read states that Home Assistant's `mqtt_statestream` integration publishes. Add this to `configuration.yaml` and restart Home Assistant. List only the entities that devices need.

```yaml
mqtt_statestream:
  base_topic: statestream
  publish_attributes: true
  include:
    entities:
      - light.desk
```

- The base topic must be `statestream`.
- `publish_attributes` is only needed for paths such as `light.desk#brightness`.
- Home Assistant publishes an entity when its state changes, not when it starts. A device gets no value for an entity that hasn't changed since you added this.
