# A bridge over USB, with ESPHome

This bridge plugs into the computer that runs Home Assistant, and uses no Wi-Fi. You build it in ESPHome, with your own config. [Set up a bridge](bridges.md) compares this with Wi-Fi and the browser.

You need:

- An ESP32 with Wi-Fi. See [Supported boards](boards.md).
- A USB cable that carries data. Many charging cables don't.
- ESPHome 2026.12 or later, for example as the Home Assistant app.
- Home Assistant with the [MQTT integration](start.md#mqtt).

## 1. Install the bridge

1. In ESPHome, create a new device, skip the installation and open its config.
2. Replace the whole config with [`bridge-usb.yaml`](https://github.com/shakogegia/espnow2mqtt/blob/main/firmware/bridge-usb.yaml). GitHub has a copy button at the top right of the file. It needs no secrets.
3. Set `chip`, under `substitutions:` at the top, to the chip of your board, in lowercase and without the dash. An ESP32-S3 is `esp32s3`, and a plain ESP32 is `esp32`.
4. Connect the board over USB and choose **Install**.

### Your own config {#yaml}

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

## 2. Add it to Home Assistant

<!--@include: ./parts/add-usb.md-->

## What's next

<!--@include: ./parts/next.md-->
