# A bridge over Wi-Fi, from the browser

This bridge joins your Wi-Fi and reaches Home Assistant over it. You install it from this page, without other software. [Set up a bridge](bridges.md) compares this with USB and ESPHome.

You need:

- An ESP32 with Wi-Fi. See [Supported boards](boards.md).
- A USB cable that carries data. Many charging cables don't.
- A computer with Chrome, Edge, or Firefox 151 or later.
- Home Assistant with the [MQTT integration](start.md#mqtt).

## 1. Install the bridge {#_1-install}

Connect the board to the computer and press the button.

<FlashButton firmware="bridge" label="Install the bridge" />

<!--@include: ./parts/browser-install.md-->

### Connect it to Wi-Fi {#_2-connect-it-to-wi-fi}

When the installation is done, the same window asks for your Wi-Fi. Use the 2.4 GHz network that Home Assistant is on. The password goes to the board over USB and stays there.

If the window doesn't ask, or you want to change the Wi-Fi later, connect the board over USB and use this button. It installs and erases nothing.

<WifiButton />

If the connection fails, the page says what to try and shows the board's log.

## 2. Add it to Home Assistant

<!--@include: ./parts/add-wifi.md-->

Home Assistant may list the same bridge under **ESPHome** too. Don't ignore it there. Adding it under **ESP-NOW** also adds it to ESPHome, which brings the bridge its updates and backup key. Your devices themselves always come [through MQTT](integration.md#mqtt-or-esphome).

## What's next

<!--@include: ./parts/next.md-->
