# A bridge over USB, with ESPHome

This bridge plugs into the computer that runs Home Assistant, and uses no Wi-Fi. You build it in ESPHome, with your own config. [Set up a bridge](bridges.md) compares this with Wi-Fi and the browser.

You need [what every setup needs](start.md#what-you-need), with MQTT in Home Assistant, and ESPHome 2026.12 or later.

## 1. Install the bridge

1. In ESPHome, select **Create device**, **Advanced set up options** and **Empty Configuration**. Enter a name, and ESPHome shows the config.
2. Replace the whole config with [`bridge-usb.yaml`](https://github.com/shakogegia/espnow2mqtt/blob/stable/firmware/bridge-usb.yaml). GitHub has a copy button at the top right of the file. It needs no secrets.
3. Set `chip`, under `substitutions:` at the top, to the chip of your board, in lowercase and without the dash. An ESP32-S3 is `esp32s3`, and a plain ESP32 is `esp32`.
4. Connect the board to your computer over USB, select **Install** and then **Plug into this computer**.

### Your own config {#yaml}

`connection: usb` is the important line:

```yaml
logger:

espnow:
  channel: 1
  max_payload_size: 1042

espnow2mqtt:
  connection: usb
  choose_channel: true
```

- The bridge uses the port of ESPHome's log, so `logger:` has to be there. If the board's USB connector goes to a serial chip, such as a CP2102 or CH340, and the chip isn't an ESP32 or ESP32-C2, add `hardware_uart: UART0` under `logger:`.
- With `max_payload_size: 1042`, ESP32 devices get their [updates](updates.md) faster. It takes up to 14 KB of memory. Without it, everything else works the same.
- With `choose_channel: true`, a new bridge takes the quietest of the channels 1, 6 and 11. Without it, it starts on the one under `espnow:`. In both cases, you can [change it](bridge.md#its-wi-fi-channel) in Home Assistant.
- Remove `ota:` if you change anything else in the config. With it, Home Assistant offers the firmware from this website as an update, which replaces your own.

## 2. Add it to Home Assistant

<!--@include: ./parts/add-usb.md-->

## What's next

<!--@include: ./parts/next.md-->
