# Bridge on a USB cable

The bridge can also plug into the computer that runs Home Assistant. It then uses no Wi-Fi: its messages go over the cable, and Home Assistant hands them to your MQTT broker. Your devices, the **ESP-NOW** page and everything else work in the same way.

You choose this for each bridge. You can have one on Wi-Fi and one on a cable.

| | On Wi-Fi | On a USB cable |
|---|---|---|
| Where it can be | Anywhere with Wi-Fi and power | At the computer that runs Home Assistant |
| It needs | Your 2.4 GHz network | A free USB port |
| Wi-Fi channel | The one of your router. If that changes, devices have to search for the bridge | The one that you choose. It stays |
| If the router is off | Devices can't reach Home Assistant | Nothing changes, if your MQTT broker runs on the same computer |

Is that computer far from your devices? Use Wi-Fi, a longer USB cable, or a [relay](range.md).

You need Home Assistant with the MQTT integration, and version 0.11.0 or later of the bridge and of the ESP-NOW integration.

## 1. Install the bridge

Do this on a computer with Chrome, Edge, or Firefox 151 or later. The [same boards](boards.md) work as for Wi-Fi.

<FlashButton firmware="bridge-usb" label="Install the USB bridge" />

It works like [the bridge for Wi-Fi](flash.md#_1-install), but it doesn't ask for a network.

## 2. Connect it to Home Assistant

1. [Install the ESP-NOW integration](home-assistant.md#install-the-integration), and add **ESP-NOW** under **Settings > Devices & services** if it isn't there yet.
2. Plug the bridge into the computer that runs Home Assistant.
3. Under **Settings > Devices & services**, open **ESP-NOW** and select **Connect a USB bridge**. Select its port.

The bridge is now on the **ESP-NOW** page, and you can [pair devices](pairing.md). It uses the broker and the login of Home Assistant's MQTT integration, so there is no password to enter.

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

Home Assistant offers new versions on the **ESP-NOW** page. It downloads them from this website and sends them over the cable, which takes a few minutes. The bridge works during that time, and then restarts.

## If it doesn't work

The bridge's card on the **ESP-NOW** page says what is wrong.

- **Home Assistant can't open the port.** The cable is unplugged, or another program uses the port, such as ESPHome with an open log. If you moved the bridge to another USB port, select **Change the port**. The names under `/dev/serial/by-id` stay the same for most boards.
- **The bridge doesn't answer.** Check that the cable carries data. If the board has the firmware for Wi-Fi, install the one from this page.
- **Home Assistant can't connect it to the MQTT broker.** Check that the MQTT integration works.

The bridge's log is in Home Assistant's own log, if you turn on **Enable debug logging** for ESP-NOW.

## With your own YAML {#yaml}

Use [`bridge-usb.yaml`](https://github.com/shakogegia/espnow2mqtt/blob/main/firmware/bridge-usb.yaml) in place of `bridge.yaml` when you [install with ESPHome](install.md). It needs no secrets. The important line is `connection: usb`:

```yaml
logger:

espnow:
  channel: 1

espnow2mqtt:
  connection: usb
```

- The bridge uses the port of ESPHome's log, so `logger:` has to be there. If the board's USB connector goes to a serial chip, such as a CP2102 or CH340, and the chip isn't an ESP32 or ESP32-C2, add `hardware_uart: UART0` under `logger:`.
- Remove `ota:` if you change anything else. With it, Home Assistant offers the firmware from this website as an update, which replaces your own.
- To update it, install it again from ESPHome. While you do that, disable ESP-NOW under **Settings > Devices & services**, or plug the bridge into another computer. Otherwise both use the port.
