# A bridge over USB, from the browser

This bridge plugs into the computer that runs Home Assistant, and uses no Wi-Fi. You install it from this page, without other software. [Set up a bridge](bridges.md) compares this with Wi-Fi and ESPHome.

You need:

- An ESP32 with Wi-Fi. See [Supported boards](boards.md).
- A USB cable that carries data. Many charging cables don't.
- A computer with Chrome, Edge, or Firefox 151 or later.
- Home Assistant with the [MQTT integration](start.md#mqtt).

## 1. Install the bridge

Connect the board to the computer with the browser and press the button. It doesn't ask for a network.

<FlashButton firmware="bridge-usb" label="Install the USB bridge" />

<!--@include: ./parts/browser-install.md-->

## 2. Add it to Home Assistant

<!--@include: ./parts/add-usb.md-->

## What's next

<!--@include: ./parts/next.md-->
