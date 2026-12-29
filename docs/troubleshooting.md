# Troubleshooting

Start with the **ESP-NOW** page or the bridge's page in Home Assistant. **Connection** says if the bridge is online, and **Last pairing result** what happened to the last device that tried to pair.

These problems have their own pages:

- [A device doesn't pair](pairing.md#a-device-doesn-t-pair)
- [A device has to pair again](pairing.md#pair-a-device-again), for example after you erased the bridge
- [A device is broken](pairing.md#replace), and you have a new board for it
- [The bridge is broken](backup.md#replace-a-broken-bridge), and you want to use another board

## The bridge doesn't appear in Home Assistant

- If you installed it from the browser, connect it over USB and use [Connect to Wi-Fi](https://shakogegia.github.io/espnow2mqtt/flash#_2-connect-it-to-wi-fi). If that fails, it says what to try and shows the log.
- If you built it with ESPHome, check in its log that Wi-Fi and MQTT connect. If they don't, check the values in ESPHome's secrets.
- Check that Home Assistant's MQTT integration uses the same broker.
- If the bridge worked before and you have set up its LED, [the LED says](led.md#what-it-shows-by-itself) if Wi-Fi or MQTT is missing.
- If it is on a USB cable, see [what its card says](#usb-bridge).
- `Setup failed` in the log means that the bridge can't use its flash or its radio. It starts again by itself after 1, 5 and 15 minutes. If it still fails then, it stays offline until you turn its power off and on, and the board is probably broken.

## A bridge on USB doesn't connect {#usb-bridge}

The bridge's card on the **ESP-NOW** page says what is wrong.

- **Home Assistant can't open the port.** The cable is unplugged, or another program uses the port, such as ESPHome with an open log. The names under `/dev/serial/by-id` stay the same for most boards. If the port has another name now, Home Assistant finds a board whose chip has USB built in, such as an ESP32-S3, C3 or C6, by itself after some seconds (from version 0.41.0). For a board with a serial chip, select **Change the port**. In Docker, [the container needs the port](usb.md#docker), and a restart after you unplugged the bridge.
- **The bridge doesn't answer.** Check that the cable carries data. If the board has the firmware for Wi-Fi, install [the one for USB](usb.md).
- **Home Assistant can't connect it to the MQTT broker.** Check that the MQTT integration works.

The bridge's log is in Home Assistant's own log, if you turn on **Enable debug logging** for ESP-NOW.

## A bridge on a cable is online, but its devices are gone {#usb-channel}

This can happen after you change a bridge from Wi-Fi to USB or a network cable, or change its channel. Give the devices a few minutes to find it. If they don't, [change the bridge's channel](bridge.md#its-wi-fi-channel) to the one that the page suggests, and wait again. Not every channel works equally well in every place. You don't have to restart or pair anything.

## Everything is unavailable at once {#no-broker}

If the **ESP-NOW** page says that Home Assistant is not connected to the MQTT broker, the bridge and the devices are fine. Nothing gets through until the broker is back.

- Check that the broker runs. If it is the Mosquitto app of Home Assistant, open it in the settings and start it.
- Check the address and the login in Home Assistant's MQTT integration.

After a restart of the broker, the bridge connects again by itself. You don't have to restart or pair anything.

## ESPHome ignores the bridge, or asks for its key {#esphome-entry}

Home Assistant reaches a bridge on Wi-Fi through its ESPHome integration, and adds the bridge there when you add it under **ESP-NOW**. It changes nothing that ESPHome has already. So in these cases the form says that you have to do something under **Settings > Devices & services** first:

- **ESPHome was told to ignore this bridge.** Somebody selected **Ignore** on it. Open the filter at the top, turn on **Show ignored**, and select **Stop ignoring** on the bridge. Then press **Submit** again.
- **ESPHome asks for something about this bridge.** ESPHome has the bridge from before, with an encryption key that the bridge lost when you installed it again with **Erase**. ESPHome shows that the bridge needs attention. Open that and confirm that the bridge has no encryption any more. Home Assistant then gives it a new key. You can also delete the bridge from ESPHome. Then press **Submit** again.
- **This bridge needs its update first.** Its firmware is older than version 0.48.0, and takes the MQTT login only in a form that everything in Home Assistant could read. Open the bridge under **ESPHome**, install the update under **Firmware**, and press **Submit** again. **Connect** on the card of a bridge says the same.

## The bridge is offline after a change of the MQTT login or address {#mqtt-login}

The bridge has its own copy of the login and the address of your MQTT broker. The address changes, for example, when you [move Home Assistant to another computer](backup.md#move-home-assistant). On the **ESP-NOW** page, its card says that it can't connect to MQTT. First change [the MQTT login for bridges](integration.md#mqtt-login) if it is no longer right: under **Settings > Devices & services > ESP-NOW**, open the menu with the three dots and select **Reconfigure**. Then press **Connect** on the card, and the bridge gets both from Home Assistant. A bridge that you built in ESPHome has them in ESPHome's secrets.

## A device was there and is now unavailable

**Last seen** on the device's page says when the bridge heard it for the last time.

- **It has no power.** A device that is always on becomes unavailable when the bridge has heard nothing from it for 5 minutes.
- **Its expiry time is over.** A device that sleeps becomes unavailable if it has an expiry time and is silent for longer. Check its battery, and set the time to at least two or three times the report interval.
- **Home Assistant restarted.** Values without an expiry time come back at once. A sensor with an expiry time can stay unavailable until its next report.
- **The MQTT broker restarted and forgot everything.** A lamp or a door is then **Unknown** until it changes. If you run Mosquitto yourself, set `persistence true` in its `mosquitto.conf`, and keep its data folder outside the container. The Mosquitto app of Home Assistant does this already.
- **The Wi-Fi channel changed.** Devices search for the bridge again by themselves. If the bridge is on a USB or a network cable and they don't find it, [try another channel](#usb-channel). For a bridge on Wi-Fi, set a fixed 2.4 GHz channel in the router so that this stays rare.
- **The signal is weak.** See **Signal strength** and **Packet loss** on the device's page. Some [small boards](boards.md#small-boards) have less range than others. A [relay](relay.md) between the device and the bridge can help.
- **Its relay is off.** If **Connected through** on the device's page shows another device, check that one.

## A device starts again by itself {#restarts}

The [activity](home-assistant.md#recent-activity) on the ESP-NOW page says why a device started. A device that crashes, hangs or loses its voltage three times in a row is also listed under [what needs attention](home-assistant.md#what-needs-attention). The device has an entity **Start** for it too, among its diagnostics, so an automation can tell you.

- **It crashed.** Its program made a mistake. Connect the device over USB and read its log, which says where. If the device is from this project's examples, [report it](https://github.com/shakogegia/espnow2mqtt/issues/new/choose).
- **It hung.** Its program was stuck until the chip's watchdog restarted it. Often it waits for a sensor that doesn't answer, so check the wires of the sensors.
- **Its voltage fell too low.** The battery is empty, or the supply can't give the current for the moments when the radio sends. A capacitor of 100 µF or more between 3.3 V and ground, close to the chip, often helps. An ESP8266 can't tell this.
- **It restarted itself.** That is normal after an update, after pairing, and after **Restart** in Home Assistant.

A device with older code says nothing. Then the list shows at most that it stopped reporting and reports again.

## A sensor of a device has no value {#no-value}

Look at [**Warnings in its log**](home-assistant.md#warnings) on the device's page. A device with code from version 0.34.0 or later sends the warnings and errors of its log, such as `sht4x: Communication with the sensor failed`. That usually means a loose wire, a wrong pin or a wrong address in the YAML. With older code, connect the device over USB and read its log. A device that is always on can also show [its whole log](home-assistant.md#log) on its page.

## A device paired but has no values

- **Home Assistant can't find it.** Open the options of the MQTT integration. Discovery must be on, with the prefix `homeassistant`. The **ESP-NOW** page says if it isn't.
- **It has no entities.** In ESPHome, every sensor and switch needs a `name` or an entry in the lists of `espnow2mqtt_device:`. ESPHome names the ones that are missing when it checks the config.
- **The sensor doesn't work.** Most measure for the first time a few seconds after the start. If a value stays **Unknown**, the log of the device over USB often says why, such as a wrong pin or address.

## A device has no new values after an update {#no-values-after-update}

Its new firmware can have something that the bridge doesn't know yet, such as a new kind of entity. Then Home Assistant keeps the entities from before, and they get no values. Update the bridge to the same version as the device, or a newer one. The values come back by themselves, and you don't have to pair again.

From version 0.36.0 of the bridge and the integration, the device's page says why the bridge can't use what the device sends. With an older bridge, look at its log.

## A command arrives late or never

- **The device sleeps.** It gets its commands when it next wakes.
- **The bridge restarted.** A command to a device that is always on can then take up to 50 seconds. Commands that waited for a sleeping device are lost, but settings are not.
- **The command waited too long.** It is dropped after the device's expiry time, or after 1 hour without one, so that an old button press doesn't act days later. For a lock, a garage door or a gate, and for a device that is always on, that is after a minute.

Settings, which are entities with the category `config`, wait for as long as it takes. A cover, a valve or a lock is never a setting.

## An action doesn't run

With the integration, look on the ESP-NOW page. It says if the device waits for your permission, or why the action failed. If the device has an automation from the blueprint, the automation decides instead.

With the [blueprint](device-actions.md#run-actions-with-the-blueprint):

- Create one automation for each device.
- Enter the MAC address as 12 lowercase hex digits, without colons.
- List both the action and the entity. The automation refuses everything else.

## A device gets no Home Assistant state

With the integration, check on the device's page that you allowed it. With `mqtt_statestream`:

- The base topic must be `statestream`, and the entity must be in its list.
- Home Assistant publishes an entity when its state changes. Change it once to see if the device then gets it.

## An update from ESPHome changes nothing

ESPHome keeps its copy of this project's code for a day, so it can miss a release that came out since then. **Update** and **Update them** on the **ESP-NOW** page get the latest release first. For **Install** in ESPHome and for **Install from ESPHome**, add `refresh: 0s` to your config, and install again:

```diff
 external_components:
   - source: github://shakogegia/espnow2mqtt@stable
+    refresh: 0s
```

An ESP8266 with code from before version 0.6.0 restarts all the time, with `Stack smashing detected` in its log. This fixes that too.

## The board doesn't show up over USB

While the chip sleeps, its USB port can disappear. Hold BOOT while you press reset, then flash it.

## Messages in the bridge's log

The bridge writes what it does into its log. These lines tell you about a problem:

| Message | Meaning |
|---|---|
| `Lost a message for …, MQTT was away for too long` | The broker was unreachable, so the bridge dropped an old event or action instead of running it late |
| `Lost a command on …, the queue is full` | Commands arrived faster than the bridge could take them |
| `Can't listen to …` | The bridge is on a USB cable and reached its limit of 352 topics. Update the integration and the bridge, and it needs far fewer |
| `Another bridge has the name …, so this one is now …` | You have more than one bridge, and this one [found a free name](another-bridge.md). Nothing to do |
| `Another bridge on this MQTT broker has the name …` | Two bridges have the same `name` in their YAML. Change one of them |
| `… now belongs to another bridge` | You paired the device with another bridge |
| `The epoch is lost, so the keys are not safe any more` | The bridge lost its stored counter and erased all keys. If it has a backup, it restores them. Otherwise pair every device again |

If none of this helps, [open an issue](https://github.com/shakogegia/espnow2mqtt/issues) with the bridge's log. Remove your Wi-Fi name and addresses from it first. With the integration, add the file from **Download diagnostics**, in the menu of **ESP-NOW** under **Settings > Devices & services**.
