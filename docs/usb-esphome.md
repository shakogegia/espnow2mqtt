# A bridge over USB, with ESPHome

You build this bridge in ESPHome, and it plugs into the computer that runs Home Assistant. It uses no Wi-Fi. If you don't need your own config, it's easier [from the browser](usb.md). [Set up a bridge](bridges.md) compares the ways.

You need:

- An ESP32 with Wi-Fi, because ESP-NOW uses the same radio. See [Supported boards](boards.md).
- A USB cable that carries data.
- Home Assistant with the [MQTT integration](start.md#mqtt).
- ESPHome 2026.12 or later, for example as the Home Assistant app.

## 1. Install the bridge

1. In ESPHome, create a new device, skip the installation and open its config.
2. Replace the whole config with [`bridge-usb.yaml`](https://github.com/shakogegia/espnow2mqtt/blob/main/firmware/bridge-usb.yaml). GitHub has a copy button at the top right of the file. It needs no secrets.
3. Set `chip`, under `substitutions:` at the top, to the chip of your board, in lowercase and without the dash. An ESP32-S3 is `esp32s3`, and a plain ESP32 is `esp32`.
4. Connect the board over USB and choose **Install**.

## 2. Add it to Home Assistant {#_2-connect-it-to-home-assistant}

1. [Install the ESP-NOW integration](integration.md#install-the-integration), and add **ESP-NOW** under **Settings > Devices & services** if it isn't there yet.
2. Close ESPHome's log, and plug the bridge into the computer that runs Home Assistant.
3. Under **Settings > Devices & services**, open **ESP-NOW** and select **Connect a USB bridge**. Select its port.

The bridge is now on the **ESP-NOW** page. It uses the broker and the login of Home Assistant's MQTT integration, so there is no password to enter. If something is wrong, see [If it doesn't work](usb.md#if-it-doesn-t-work).

## Your own config {#yaml}

`connection: usb` is the important line:

```yaml
logger:

espnow:
  channel: 1

espnow2mqtt:
  connection: usb
```

- The bridge uses the port of ESPHome's log, so `logger:` has to be there. If the board's USB connector goes to a serial chip, such as a CP2102 or CH340, and the chip isn't an ESP32 or ESP32-C2, add `hardware_uart: UART0` under `logger:`.
- Remove `ota:` if you change anything else in the config. With it, Home Assistant offers the firmware from this website as an update, which replaces your own.

## Updates

To update it, install it again from ESPHome. While you do that, disable ESP-NOW under **Settings > Devices & services**, or plug the bridge into another computer. Otherwise both use the port.

## Next steps

- [Try a test device](test-device.md), or [make a first device with ESPHome](esphome.md#first-device).
- [Set its Wi-Fi channel](usb.md#its-wi-fi-channel), if your router uses the same one.
