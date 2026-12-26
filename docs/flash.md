# A bridge over Wi-Fi, from the browser

This bridge joins your Wi-Fi and reaches Home Assistant over it. You install it from this page, without other software. You can also [install it with ESPHome](install.md), or connect it [over USB](usb.md) instead. [Set up a bridge](bridges.md) compares them.

You need:

- An ESP32 board with Wi-Fi: an ESP32, S2, S3, C2, C3, C5, C6 or C61. See [Supported boards](boards.md). An ESP8266 can't be the bridge.
- A USB cable that carries data. Many charging cables don't.
- A computer with Chrome, Edge, or Firefox 151 or later.
- Home Assistant with the [MQTT integration](start.md#mqtt).

## 1. Install the bridge {#_1-install}

Connect the board to the computer and press the button.

<FlashButton firmware="bridge" label="Install the bridge" />

Pick the board's port in the list. If several look alike, unplug the board to see which one disappears. If the installation doesn't start, hold the **BOOT** button on the board while you press **RESET**, and try again.

If the board was a bridge before, don't choose to erase it. That deletes its paired devices.

## 2. Connect it to Wi-Fi

When the installation is done, the same window asks for your Wi-Fi. Use the 2.4 GHz network that Home Assistant is on. The password goes to the board over USB and stays there.

If the window doesn't ask, or you want to change the Wi-Fi later, connect the board over USB and use this button. It installs and erases nothing.

<WifiButton />

If the connection fails, the page says what to try and shows the board's log.

## 3. Add it to Home Assistant

1. [Install the ESP-NOW integration](home-assistant.md#install-the-integration) and restart Home Assistant if it asks.
2. Open **Settings > Devices & services**. The bridge is listed as discovered under **ESP-NOW**. Add it. It gets the login for your MQTT broker from Home Assistant.

Home Assistant may list the same bridge under **ESPHome** too. Don't ignore it there. Adding it under **ESP-NOW** also adds it to ESPHome, which brings the bridge its updates and backup key. Your devices themselves always come [through MQTT](home-assistant.md#mqtt-or-esphome).

**ESP-NOW** is now in the sidebar, and shows the bridge as online.

::: details Without the integration
1. In **Settings > Devices & services**, add the bridge that ESPHome discovered.
2. In **Developer tools > Actions**, search for `connect_mqtt`, fill in the user name and password of your MQTT broker and run it. Leave the host empty if the broker runs on the same machine as Home Assistant. The bridge keeps the login if it works, and says why if it doesn't.

The bridge then also shows up under the MQTT integration, with **Pair new devices** and the other controls.
:::

## What's next

1. [Try the test device](test-device.md) on a second board. There is nothing to wire.
2. [Make your own device](devices.md), or start from one of the [examples](examples.md).

Later, [look after the bridge](bridge.md) says how updates, the backup and the LED work.

## What is in the firmware

It is built by GitHub from the [public source code](https://github.com/shakogegia/espnow2mqtt), for each release. It contains no accounts or passwords, and it only contacts your Wi-Fi, Home Assistant, your MQTT broker and this website.

It also contains ESPHome and Espressif's Wi-Fi libraries, and as a whole it is under the GPL-3.0. [The list of its parts](../firmware/SOURCES.md) says where the source code of each one is.
