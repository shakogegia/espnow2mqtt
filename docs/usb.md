# A bridge over USB, from the browser

This bridge plugs into the computer that runs Home Assistant, and uses no Wi-Fi. You install it from this page, without other software. [Set up a bridge](bridges.md) compares this with Wi-Fi and ESPHome.

You need [what every setup needs](start.md#what-you-need), with MQTT in Home Assistant, and a computer with Chrome, Edge, or Firefox 151 or later.

## 1. Install the bridge

Connect the board to the computer with the browser and press the button. It doesn't ask for a network.

<FlashButton firmware="bridge-usb" label="Install the USB bridge" />

<!--@include: ./parts/browser-install.md-->

## 2. Add it to Home Assistant

<!--@include: ./parts/add-usb.md-->

Do you want it on Wi-Fi later? It can [switch](switch-connection.md) without pairing your devices again.

## What's next

<!--@include: ./parts/next.md-->
