# A bridge over Wi-Fi, from the browser

This bridge joins your Wi-Fi and reaches Home Assistant over it. You install it from this page, without other software. [Set up a bridge](bridges.md) compares this with USB and ESPHome.

You need [what every setup needs](start.md#what-you-need), with MQTT in Home Assistant, and a computer with Chrome, Edge, or Firefox 151 or later.

## 1. Install the bridge {#_1-install}

Connect the board to the computer and press the button.

<FlashButton firmware="bridge" label="Install the bridge" />

<!--@include: ./parts/browser-install.md-->

### Connect it to Wi-Fi {#_2-connect-it-to-wi-fi}

When the installation is done, the same window asks for your Wi-Fi. Use the 2.4 GHz network that Home Assistant is on. The password goes to the board over USB and stays there.

If the window doesn't ask, or you want to change the Wi-Fi later, connect the board over USB and use this button. It installs and erases nothing.

<WifiButton />

If the connection fails, the page says what to try and shows the board's log.

The bridge now needs only power. You can unplug it from the computer and plug it into any USB charger, best in the middle of your devices.

## 2. Add it to Home Assistant

<!--@include: ./parts/add-wifi.md-->

Home Assistant may list the same bridge as discovered under **ESPHome** too. Leave that entry as it is, and don't select **Ignore**. When you add the bridge under **ESP-NOW**, it is added to ESPHome too, which brings the bridge its updates and backup key. Your devices themselves always come [through MQTT](integration.md#mqtt-or-esphome).

Do you want it on a USB cable later? It can [switch](switch-connection.md) without pairing your devices again.

## What's next

<!--@include: ./parts/next.md-->
