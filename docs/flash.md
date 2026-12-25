# Install from your browser

The bridge is an ESP32 that connects your devices to Home Assistant. You can install it from this page, without ESPHome or any other software.

You need:

- An ESP32 board with Wi-Fi: an ESP32, S2, S3, C2, C3, C5, C6 or C61. An ESP8266, such as a NodeMCU or a D1 mini, can't be the bridge, but it can be a [device](#test-device).
- A USB cable that carries data. Many charging cables don't.
- A computer with Chrome or Edge.
- Home Assistant with an MQTT broker, such as the Mosquitto add-on, and the MQTT integration.

If something doesn't work, please [report it](https://github.com/shakogegia/espnow2mqtt/issues/new/choose).

## 1. Install

Connect the board to the computer and press the button.

<FlashButton firmware="bridge" label="Install the bridge" />

Pick the board's port in the list. If several look alike, unplug the board to see which one disappears. If the installation doesn't start, hold the **BOOT** button on the board while you press **RESET**, and try again.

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

## 4. Try it with a second board {#test-device}

The test device needs only a board: nothing to wire and nothing to fill in. It sends a measurement, and has a switch and a button to try.

1. Connect a second board, an ESP32 or an ESP8266, and install the test device on it.

   <FlashButton firmware="test-device" label="Install the test device" />

2. In Home Assistant, start pairing: **Pair new device** on the **ESP-NOW** page, or **Pair new devices** on the bridge's own page.

   <picture>
     <source media="(prefers-color-scheme: dark)" srcset="./images/page-pairing-dark.webp">
     <img width="260" src="./images/page-pairing-light.webp" alt="The page looks for a device for two minutes, and says to power the device now, close to the bridge.">
   </picture>

3. Hold the board within about a meter of the bridge.

**ESP-NOW test device** appears in Home Assistant. Press **BOOT** on the board, or **FLASH** on a NodeMCU, and its **Button** event fires. It has no Wi-Fi, so you update it by installing it again over USB.

On an ESP32 it sends the chip's temperature, and the switch only shows up in the log. On an ESP8266 it sends the supply voltage, and the switch turns on the blue LED. Leave the A0 pin unconnected, because the voltage is measured there. A D1 mini and an ESP-01 have no button: connect GPIO0 (**D3** on the D1 mini) to GND for a moment instead. An ESP8266 needs at least 1 MB of flash, which only the oldest ESP-01 boards don't have.

When it works, [make your own device](devices.md).

## Updates

When there is a new version, Home Assistant offers it on the **ESP-NOW** page and on the bridge's own page. The bridge downloads it from this website. It keeps its Wi-Fi, its login and its devices.

The bridge looks for a new version when it starts and every 6 hours. To look now, press **Check for updates** on the bridge's page. If there is a new version, **Firmware** on the same page offers it after a few seconds. If nothing changes, there is none, or the bridge couldn't reach this website, which its log says.

A bridge with version 0.8.1 or older doesn't have the button. Open **Settings > System > Updates** in Home Assistant and select **Check for updates** at the top. That works for every version, and checks everything else in Home Assistant too.

If you install from this page again, don't choose to erase the board. That deletes the paired devices, and only a [backup](home-assistant.md#backup-of-the-bridge) brings them back. Without one, you have to [pair each device again](troubleshooting.md#pair-a-device-again), with a button on the device.

## Change from your own YAML {#from-yaml}

You can install this firmware on a board that runs a bridge from your own YAML. Choose to erase the board, go through the steps above and pair your devices again. In step 3, the integration replaces the old encryption key in ESPHome's entry. Without the integration, first delete the bridge from **ESPHome** in **Settings > Devices & services**.

To go back, install your YAML over USB. Home Assistant then asks for the key from your secrets.

## More than one bridge

If one bridge can't reach every device, install a second one in the same way. See [Add another bridge](install.md#add-another-bridge).

## What is in the firmware

It is built by GitHub from the [public source code](https://github.com/shakogegia/espnow2mqtt), for each release. It contains no accounts or passwords, and it only contacts your Wi-Fi, Home Assistant, your MQTT broker and this website.

It also contains ESPHome and Espressif's Wi-Fi libraries, and as a whole it is under the GPL-3.0. [The list of its parts](../firmware/SOURCES.md) says where the source code of each one is.
