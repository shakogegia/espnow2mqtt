# Troubleshooting

Start with the bridge's page in Home Assistant. **Last pairing** says what happened to the last device that tried to pair, and **Connectivity** says if the bridge is online.

## The bridge doesn't appear in Home Assistant

- Check in the bridge's log that Wi-Fi and MQTT connect. If they don't, check the values in ESPHome's secrets.
- Check that Home Assistant's MQTT integration uses the same broker.
- `Setup failed` in the log means that the bridge can't use its flash or its radio.

## A device doesn't pair

| Last pairing | What to do |
|---|---|
| `Nobody paired in time` | **Permit join** turns off after 2 minutes. Turn it on again, then reset the device |
| `Refused, TooFarAway` | Move the device to within about a meter of the bridge |
| `Refused, TooManyDevices` | The bridge holds 32 devices. Press **Forget** on one that you don't use |

If **Last pairing** doesn't change at all:

- A device that was paired before doesn't look for a new bridge by itself, also not after **Forget**. Start pairing on the device. The examples use the BOOT button. See [Make a device](devices.md#rules-for-both).
- A device on a battery looks for a bridge for only a minute after a reset. Turn on **Permit join** first, then press reset.
- If the device has a pairing code, type the same code into **Pairing code** on the bridge's page.

## A device was there and is now unavailable

- **Sensors expire.** If the device sets an expiry time, its sensors become unavailable when reports stop. Check its battery, and set the time to at least two or three times the report interval.
- **Home Assistant restarted.** Values without an expiry time come back at once. A sensor with an expiry time can stay unavailable until its next report.
- **The Wi-Fi channel changed.** Devices search for the bridge again by themselves. Set a fixed 2.4 GHz channel in the router so that this stays rare.
- **The signal is weak.** See **Signal strength** and **Packet loss** on the device's page.

## A command arrives late or never

A sleeping device gets its commands when it next wakes. After the bridge restarts, a command to a device that is always on can take up to 50 seconds.

A command that waits for longer than the device's expiry time, or 1 hour without one, is dropped, so that an old button press doesn't act days later. Settings, which are entities with the category `config`, don't expire.

A restart of the bridge drops the commands that wait for devices.

## An action doesn't run

- Create one automation from the blueprint for each device. See [Actions and states](home-assistant.md#let-devices-run-actions).
- Enter the MAC address as 12 lowercase hex digits, without colons.
- List both the action and the entity. The automation refuses everything else.

## A device gets no Home Assistant state

- The base topic of `mqtt_statestream` must be `statestream`, and the entity must be in its list.
- Home Assistant publishes an entity when its state changes. Change it once to see if the device then gets it.

## The board doesn't show up over USB

While the chip sleeps, its USB port can disappear. Hold BOOT while you press reset, then flash it.

## Messages in the bridge's log

| Message | Meaning |
|---|---|
| `Lost a message for …, MQTT was away for too long` | The broker was unreachable, so the bridge dropped an old event or action instead of running it late |
| `Lost a command on …, the queue is full` | Commands arrived faster than the bridge could take them |
| `Can't listen to …` | The bridge reached its limit of 320 topics |
| `The epoch is lost, so the keys are not safe any more` | The bridge lost its stored counter and erased all keys. Pair every device again |

If none of this helps, [open an issue](https://github.com/shakogegia/espnow2mqtt/issues) with the bridge's log. Remove your Wi-Fi name and addresses from it first.
