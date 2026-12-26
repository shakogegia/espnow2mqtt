# A bridge over USB, from the browser

This bridge plugs into the computer that runs Home Assistant. It uses no Wi-Fi: its messages go over the cable, and Home Assistant hands them to your MQTT broker. Your devices, the **ESP-NOW** page and everything else work in the same way.

You install it from this page, without other software. You can also [install it with ESPHome](usb-esphome.md). [Set up a bridge](bridges.md) compares USB with Wi-Fi.

You need Home Assistant with the [MQTT integration](start.md#mqtt), and version 0.11.0 or later of the bridge and of the ESP-NOW integration.

## 1. Install the bridge

Do this on a computer with Chrome, Edge, or Firefox 151 or later. The [same boards](boards.md) work as for Wi-Fi.

<FlashButton firmware="bridge-usb" label="Install the USB bridge" />

It works like [the bridge for Wi-Fi](flash.md#_1-install), but it doesn't ask for a network.

## 2. Connect it to Home Assistant

1. [Install the ESP-NOW integration](home-assistant.md#install-the-integration), and add **ESP-NOW** under **Settings > Devices & services** if it isn't there yet.
2. Plug the bridge into the computer that runs Home Assistant.
3. Under **Settings > Devices & services**, open **ESP-NOW** and select **Connect a USB bridge**. Select its port.

The bridge is now on the **ESP-NOW** page. [Try a test device](test-device.md), or [pair your own](pairing.md). It uses the broker and the login of Home Assistant's MQTT integration, so there is no password to enter. Home Assistant lets it use only the [topics of a bridge](design.md#mqtt-topics).

Does Home Assistant run in a container or in a virtual machine? Then hand the USB port over to it first. In Docker, that is `devices` in the compose file, with the name of the port under `/dev/serial/by-id`.

## Its Wi-Fi channel

The devices still talk to the bridge by radio, on a Wi-Fi channel. The bridge starts on channel 1. If your router uses the same one, choose another: click the pencil on the bridge's card, and then **Change** next to **Wi-Fi channel**. Channels 1, 6 and 11 don't overlap.

Your devices search for the bridge and find it on its new channel. You don't pair them again.

## Change a bridge from Wi-Fi to USB, or back

Install the other firmware on the same board, and **don't choose to erase it**. The board keeps its paired devices.

- **From Wi-Fi to USB:** connect it as in [step 2](#_2-connect-it-to-home-assistant). Then delete the old bridge under **Settings > Devices & services > ESPHome**.
- **From USB to Wi-Fi:** delete it under **Settings > Devices & services > ESP-NOW**. Then follow the steps to [connect it to Wi-Fi](flash.md#_2-connect-it-to-wi-fi).

If you want to use another board, [replace the bridge](bridge.md#replace-a-broken-bridge). A bridge on a cable can take over from one on Wi-Fi, and the other way around.

## Updates

This is about a bridge from the browser. One that you [built in ESPHome](usb-esphome.md#updates) is updated there.

Home Assistant offers new versions on the **ESP-NOW** page. It downloads them from this website and sends them over the cable, which takes a few minutes. The bridge works during that time, and then restarts.

## If it doesn't work

The bridge's card on the **ESP-NOW** page says what is wrong.

- **Home Assistant can't open the port.** The cable is unplugged, or another program uses the port, such as ESPHome with an open log. If you moved the bridge to another USB port, select **Change the port**. The names under `/dev/serial/by-id` stay the same for most boards.
- **The bridge doesn't answer.** Check that the cable carries data. If the board has the firmware for Wi-Fi, install the one from this page.
- **Home Assistant can't connect it to the MQTT broker.** Check that the MQTT integration works.

The bridge's log is in Home Assistant's own log, if you turn on **Enable debug logging** for ESP-NOW.
