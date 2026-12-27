# Extend the range

If a device is too far from the bridge, first look for a better place. If that isn't enough, add a relay or another bridge.

## Find a better place first {#place}

The **ESP-NOW** page shows the signal and the packet loss of each device. Often it is enough to:

- put the bridge in the middle of your devices, away from metal and from the inside of a cupboard. On a USB cable, a longer cable helps.
- turn the device, or move it a little, so that its antenna isn't against a wall or a battery.
- take a board with a better antenna. Some [small boards](boards.md#small-boards) have a weak signal.

## A relay or another bridge? {#relay-or-bridge}

A relay is one of your normal devices that also helps others, such as a smart plug. It keeps doing its own work, so you don't need a board only for that. Another bridge is a second connection to Home Assistant, with devices of its own.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/sketches/range-dark.svg">
  <img width="560" src="./images/sketches/range-light.svg" alt="With a relay, a garden sensor reaches the bridge through a plug. With another bridge, a second building has a bridge and devices of its own, and both bridges talk to Home Assistant.">
</picture>

| | [A relay](relay.md) | [Another bridge](another-bridge.md) |
|---|---|---|
| Take it if | A few devices are out of range, such as in the garden | A place with Wi-Fi has many devices, such as a second building, or you have more than 32 |
| It needs | Mains power, no Wi-Fi | Wi-Fi, or a USB cable to the Home Assistant computer |
| How far it goes | Up to two relays in a row, not three | Anywhere with Wi-Fi |
| Devices belong to | The bridge that you have | The new bridge |
| Room for more devices | No, it counts as one of the 32 | 32 more |

**Not sure? Take [a relay](relay.md).** A spare board becomes one [from the browser](relay.md#browser). If two relays in a row don't reach far enough, add another bridge. You can use both together, and each bridge can have relays of its own.
