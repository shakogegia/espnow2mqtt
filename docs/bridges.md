# Set up a bridge

The bridge, or gateway, is an ESP32 that connects your devices to Home Assistant. You need one. It works the same whichever way you choose here, and you can change it later.

| | [On Wi-Fi](flash.md) | [On a USB cable](usb.md) | [With ESPHome](install.md) |
|---|---|---|---|
| Good for | Most homes | A bridge right at the Home Assistant computer | Your own config |
| You install it | From the browser | From the browser | In ESPHome |
| Where it can be | Anywhere with Wi-Fi and power | At the computer that runs Home Assistant | Either |
| It needs | Your 2.4 GHz network | A free USB port | ESPHome, and some YAML |

**Not sure? Take [Wi-Fi](flash.md).** You can put the bridge in the middle of your devices, and nothing has to be plugged into Home Assistant.

## Wi-Fi or USB?

Your devices never join your Wi-Fi, in both cases. The difference is how the bridge itself reaches Home Assistant.

- **If the router is off,** a bridge on Wi-Fi can't reach Home Assistant. One on a cable still can, if your MQTT broker runs on the same computer.
- **If the router changes its channel,** a bridge on Wi-Fi follows it, and the devices have to search for it. On a cable, the channel is the one that you choose, and it stays.
- **If the Home Assistant computer is far from your devices,** use Wi-Fi, a longer USB cable, or a [relay](range.md).

[Change a bridge from one to the other](usb.md#change-a-bridge-from-wi-fi-to-usb-or-back) without pairing your devices again. You can also have [more than one bridge](range.md#add-another-bridge), each in its own way.

## When it runs

- [Try the test device](test-device.md), or [make your own](devices.md).
- [Look after the bridge](bridge.md): updates, backup and its LED.
- [Print a case](enclosure.md) for it.
