# Troubleshooting

Start with the bridge's page in Home Assistant. **Last pairing result** says what happened to the last device that tried to pair, and **Connection** says if the bridge is online.

## The bridge doesn't appear in Home Assistant

- If you installed it from the browser, connect it over USB and use [Connect to Wi-Fi](https://shakogegia.github.io/espnow2mqtt/flash#_2-connect-it-to-wi-fi). If that fails, it says what to try and shows the log.
- If you built it with ESPHome, check in its log that Wi-Fi and MQTT connect. If they don't, check the values in ESPHome's secrets.
- Check that Home Assistant's MQTT integration uses the same broker.
- `Setup failed` in the log means that the bridge can't use its flash or its radio.

## The bridge is offline after a change of the MQTT password

The bridge has its own copy of the login. On the **ESP-NOW** page, its card says that it can't connect to MQTT. Press **Connect** there, and it gets the new login from Home Assistant. A bridge from your own YAML has the login in ESPHome's secrets.

## A device doesn't pair

| Last pairing result | What to do |
|---|---|
| `No device asked to pair in time` | **Pair new devices** turns off after 2 minutes. Turn it on again, then take the device's power off and on |
| `Refused …: too far away` | Hold the device within a meter of the bridge. A relay doesn't help here |
| `Refused …: the bridge is full` | The bridge holds 32 devices. Press **Forget device** on one that you don't use |
| `Refused …: it is already paired` | The bridge has a device with this address. If it is yours and lost its key, press **Forget device** on its page, then pair it again |
| `Refused …: it has another version` | Update the bridge and flash the device again, both with the same version of espnow2mqtt |
| `Device … did not finish` | Check the device's pairing code and try again |
| `Paired, but can't show its entities` | The message ends with the reason. Correct the device's config and flash it again |
| `The bridge lost its keys` | [Pair every device again](#pair-a-device-again), unless the bridge restores them from its backup |

If **Last pairing result** doesn't change at all:

- A device that was paired with another bridge doesn't look for a new one by itself. [Pair it again](#pair-a-device-again) with its button.
- After **Forget device**, a device on a battery looks for a bridge only when its power comes on, or on an ESP32 also after a reset. If the bridge restarted before the device sent something, the device doesn't know that it was forgotten. Start pairing on the device then too.
- A device on a battery looks for a bridge for only a minute. Turn on **Pair new devices** first, then take its power off and on. On an ESP32 you can also press reset, but a sleeping ESP8266 takes that for a normal wake.
- If the device has a pairing code, type the same code into **Pairing code** on the bridge's page.

## Pair a device again

A paired device keeps the key of its bridge and talks to that bridge only. It doesn't look for another one by itself, or anyone nearby could take it over. So you have to tell the device to pair again if:

- you erased the bridge or replaced it, and there was no [backup](home-assistant.md#backup-of-the-bridge) to restore. With a backup, the devices come back by themselves.
- you want to move the device to another bridge.

1. In Home Assistant, turn on **Pair new devices** on the bridge's page, or select **Pair new device** on the **ESP-NOW** page. You have 2 minutes.
2. Hold the device within about a meter of the bridge, and use its button. With our examples and the test device:

   | Device | What to press |
   |---|---|
   | ESP32 on mains power, and the test device | Hold **BOOT** for 3 seconds, then let go |
   | ESP8266 on mains power | Hold **FLASH** for 3 seconds, then let go |
   | ESP32 on a battery | Press reset and let go. Then hold **BOOT** right away for 2 seconds |
   | ESP8266 on a battery | Turn the power off and on. Then hold **FLASH** right away for 2 seconds |

BOOT and FLASH are small buttons on most boards. Both are the same kind of button, and the name depends on the board. Don't hold it while the board starts, because that starts the mode for installing firmware. If this happens, press reset.

Your own device needs [a button or another way to start pairing](devices.md#rules-for-both). A device that you removed with **Forget device** looks for a bridge by itself, so it needs no button.

## A device was there and is now unavailable

- **Sensors expire.** If the device sets an expiry time, its sensors become unavailable when reports stop. Check its battery, and set the time to at least two or three times the report interval.
- **Home Assistant restarted.** Values without an expiry time come back at once. A sensor with an expiry time can stay unavailable until its next report.
- **The Wi-Fi channel changed.** Devices search for the bridge again by themselves. Set a fixed 2.4 GHz channel in the router so that this stays rare.
- **The signal is weak.** See **Signal strength** and **Packet loss** on the device's page. A [relay](devices.md#extend-the-range) between the device and the bridge can help.
- **Its relay is off.** If **Connected through** on the device's page shows another device, check that one.

## A command arrives late or never

A sleeping device gets its commands when it next wakes. After the bridge restarts, a command to a device that is always on can take up to 50 seconds.

A command that waits for longer than the device's expiry time, or 1 hour without one, is dropped, so that an old button press doesn't act days later. A command for a lock, a garage door or a gate is dropped after a minute, and so is one for a device that is always on. Settings, which are entities with the category `config`, don't expire. A cover, a valve or a lock is never a setting.

A restart of the bridge drops the commands that wait for devices, but not the settings.

## An action doesn't run

With the integration, look on the ESP-NOW page. It says if the device waits for your permission, or why the action failed. If the device has an automation from the blueprint, the automation decides instead.

With the [blueprint](home-assistant.md#run-actions-with-the-blueprint):

- Create one automation for each device.
- Enter the MAC address as 12 lowercase hex digits, without colons.
- List both the action and the entity. The automation refuses everything else.

## A device gets no Home Assistant state

With the integration, check on the device's page that you allowed it. With `mqtt_statestream`:

- The base topic must be `statestream`, and the entity must be in its list.
- Home Assistant publishes an entity when its state changes. Change it once to see if the device then gets it.

## Replace a broken bridge

A new board can take over with all devices, if the bridge made a [backup](home-assistant.md#backup-of-the-bridge). Turn off the old board first, and don't use it as a bridge again.

**A bridge from the browser, with the integration**

1. [Install the bridge](flash.md) on another board, and add it when Home Assistant finds it.
2. Wait until its devices are on the **ESP-NOW** page. Home Assistant gives the new bridge the backup key, and the bridge restores them.

If the devices don't come, look at the old bridge on the **ESP-NOW** page. If it is listed as offline with a **Replace** button, press that. This happens if you have several bridges, or if the old one was still on when the new one came. It needs a new bridge that you haven't paired anything with.

If you started over with a new Home Assistant, the page says that the backup was made with another key. Enter your copy of the key there before you pair any device.

**A bridge from your own YAML**

Flash another board with the same config and the same secrets, with the [backup key](install.md#back-up-the-bridge-s-keys) in them. Change `variant` if the chip is different. If the bridge has a `name`, keep it.

**Good to know**

- The devices find the new bridge without pairing. You can send a command to a device once it has reported.
- **Backup** says `Not readable, made with another backup key` if the new board has a different key. Give it the old one. If you already paired a device on it, it no longer restores. The old backup is then kept in the retained MQTT message `espnow2mqtt/<name>/backup_old`. The name is `bridge`, unless you have several bridges.
- To start without the old devices but with the same key, first delete the retained MQTT message `espnow2mqtt/<name>/backup`.
- Without a backup, [pair every device again](#pair-a-device-again).

## The board doesn't show up over USB

While the chip sleeps, its USB port can disappear. Hold BOOT while you press reset, then flash it.

## Messages in the bridge's log

| Message | Meaning |
|---|---|
| `Lost a message for …, MQTT was away for too long` | The broker was unreachable, so the bridge dropped an old event or action instead of running it late |
| `Lost a command on …, the queue is full` | Commands arrived faster than the bridge could take them |
| `Can't listen to …` | The bridge reached its limit of 352 topics |
| `Another bridge has the name …, so this one is now …` | You have more than one bridge, and this one [found a free name](install.md#add-another-bridge). Nothing to do |
| `Another bridge on this MQTT server has the name …` | Two bridges have the same `name` in their YAML. Change one of them |
| `… now belongs to another bridge` | You paired the device with another bridge |
| `The epoch is lost, so the keys are not safe any more` | The bridge lost its stored counter and erased all keys. If it has a backup, it restores them. Otherwise pair every device again |

If none of this helps, [open an issue](https://github.com/shakogegia/espnow2mqtt/issues) with the bridge's log. Remove your Wi-Fi name and addresses from it first.
