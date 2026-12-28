# A bridge on a network cable, from the browser

This bridge plugs into your router or switch with a network cable, and uses no Wi-Fi. You install it from this page, without other software. [Set up a bridge](bridges.md) compares this with Wi-Fi and USB.

- **Its radio works only for your devices.** The bridge has a channel of its own, so your devices don't have to search for it when the router changes its channel.
- **It can be anywhere with a network socket**, such as in the middle of the home. If the board and your switch can do PoE, the network cable also brings the power.

::: warning Nobody has tried this on a board yet
The firmware is built and checked automatically, but we have no board with a network socket. This way to install it is new in version 0.37.0. **Did yours work, or not? [Tell us](https://github.com/shakogegia/espnow2mqtt/issues/new?template=board.yml).**
:::

You need [what every setup needs](start.md#what-you-need), with MQTT in Home Assistant, a computer with Chrome, Edge, or Firefox 151 or later, and one of the boards in the list below. For another board, [build the bridge in ESPHome](ethernet.md) with its pins.

## 1. Install the bridge

Connect the board to the computer over USB. Choose your board, and press the button. It doesn't ask for a network.

<FlashButton
  firmware="bridge-ethernet"
  label="Install the bridge"
  :boards="{
    'wt32-eth01': 'WT32-ETH01',
    'olimex-esp32-poe': 'Olimex ESP32-POE or ESP32-POE-ISO',
    'lilygo-t-eth-lite': 'LilyGO T-ETH-Lite with an ESP32',
    'waveshare-esp32-s3-eth': 'Waveshare ESP32-S3-ETH',
  }"
/>

<!--@include: ./parts/browser-install.md-->

- **WT32-ETH01:** it has no USB port. Connect a USB serial adapter with 3.3 V signals: `TXD` to `RX0`, `RXD` to `TX0`, and `GND` to `GND`. Connect `IO0` to `GND` while you plug in the power, and remove that wire after the installation.
- **Olimex:** the board with a WROVER module has other pins, so [build that one in ESPHome](ethernet.md#boards).

Then plug in the network cable, and restart the board. It needs only that cable and power from now on.

## 2. Add it to Home Assistant

<!--@include: ./parts/add-wifi.md-->

Home Assistant may list the same bridge as discovered under **ESPHome** too. Leave that entry as it is, and don't select **Ignore**. When you add the bridge under **ESP-NOW**, it is added to ESPHome too, which brings the bridge its updates and backup key.

If Home Assistant doesn't find the bridge, look first if the lights of the network socket are on. If they stay off, you may have installed the firmware of another board. Install the right one over it.

## From Wi-Fi or USB to a network cable {#switch}

If this board is your bridge already, install this firmware without erasing the board. It keeps its devices, and stays on the channel that it had.

With a new board, press **Replace** on the card of your bridge on the **ESP-NOW** page, and follow [the steps](backup.md#replace-a-broken-bridge). The new board gets your devices from the backup, and you don't pair them again.

## What's next

<!--@include: ./parts/next.md-->
