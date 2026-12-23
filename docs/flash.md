# Install from your browser

The bridge is an ESP32 that connects your devices to Home Assistant. You can install it from this page, without ESPHome or any other software.

You need:

- An ESP32 board with Wi-Fi. Any of them will do: ESP32, S2, S3, C2, C3, C5, C6 or C61.
- A USB cable that carries data. Many charging cables don't.
- A computer with Chrome or Edge.
- Home Assistant with an MQTT broker, such as the Mosquitto add-on, and the MQTT integration.

The firmware hasn't run on real boards yet, so expect problems, and please [report what happens](https://github.com/shakogegia/espnow2mqtt/issues/new/choose).

## 1. Install

Connect the board to the computer and press the button.

<FlashButton firmware="bridge" label="Install the bridge" />

Pick the board's port in the list. If several look alike, unplug the board to see which one disappears. If the installation doesn't start, hold the **BOOT** button on the board while you press **RESET**, and try again.

## 2. Connect it to Wi-Fi

When the installation is done, the same window asks for your Wi-Fi. Use the 2.4 GHz network that Home Assistant is on. The password goes to the board over USB and stays there.

If the window doesn't ask, press **RESET** on the board, press the button above again and choose **Connect to Wi-Fi**.

## 3. Add it to Home Assistant

The easy way is the project's own integration. It sets up the bridge, and adds an **ESP-NOW** page for your devices.

1. In [HACS](https://hacs.xyz), open the menu at the top right, choose **Custom repositories** and add `https://github.com/shakogegia/espnow2mqtt` as an **Integration**. Download **ESP-NOW** and restart Home Assistant.
2. Open **Settings > Devices & services**. The new bridge is listed as discovered. Add it, and Home Assistant gives it the MQTT login.

::: details Without the integration
1. Open **Settings > Devices & services**. ESPHome lists **ESP-NOW Bridge** as discovered. Add it.
2. In **Developer tools > Actions**, search for `connect_mqtt`, fill in your MQTT login and run it. Leave the host empty if the broker runs on the same machine as Home Assistant. The bridge keeps the login if it works, and says why if it doesn't.

The bridge then also shows up under the MQTT integration, with **Pair new devices** and the other controls.
:::

## 4. Try it with a second board

The test device needs only a board: nothing to wire and nothing to fill in. It sends the chip's temperature, and has a switch and a button to try.

1. Connect a second ESP32 board and install the test device on it.

   <FlashButton firmware="test-device" label="Install the test device" />

2. In Home Assistant, start pairing: **Pair new device** on the **ESP-NOW** page, or **Pair new devices** on the bridge's own page.
3. Hold the board within about a meter of the bridge.

**ESP-NOW test device** appears in Home Assistant. Press **BOOT** on the board, and its **Button** event fires. It has no Wi-Fi, so you update it by installing it again over USB.

When it works, [make your own device](devices.md).

## Updates

When there is a new version, Home Assistant offers it on the bridge's page. The bridge downloads it from this website. It keeps its Wi-Fi, its login and its devices.

If you install from this page again and choose to erase the board, you have to pair every device again.

## What is in the firmware

It is built by GitHub from the [public source code](https://github.com/shakogegia/espnow2mqtt), for each release. It contains no accounts or passwords, and it only contacts your Wi-Fi, Home Assistant, your MQTT broker and this website.

It also contains ESPHome and Espressif's Wi-Fi libraries, and as a whole it is under the GPL-3.0. [The list of its parts](../firmware/SOURCES.md) says where the source code of each one is.
