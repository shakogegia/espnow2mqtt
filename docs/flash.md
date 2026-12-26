# Install the bridge from your browser

The bridge, or gateway, is an ESP32 that connects your devices to Home Assistant. You install it from this page, without other software. After that you try it with a second board.

You need:

- An ESP32 board with Wi-Fi: an ESP32, S2, S3, C2, C3, C5, C6 or C61. An ESP8266, such as a NodeMCU or a D1 mini, can't be the bridge, but it can be a [device](#test-device).
- A USB cable that carries data. Many charging cables don't.
- A computer with Chrome, Edge, or Firefox 151 or later.
- Home Assistant with the MQTT integration. If you don't have it yet, [add it first](#mqtt).

Not sure about your board? See [Boards](boards.md). The bridge on this page uses your Wi-Fi. If you want to plug it into the computer that runs Home Assistant, install the [bridge for a USB cable](usb.md). If you want your own config, [install with ESPHome](install.md).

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

**ESP-NOW test device** appears in Home Assistant. Turn on its **LED** switch, and the LED on the board follows. Press **BOOT** on the board briefly, or **FLASH** on a NodeMCU, and its **Button** event fires. An [automation can start from it](actions.md#button). If it doesn't appear, see [A device doesn't pair](pairing.md#a-device-doesn-t-pair).

::: details What it does on each chip
- **ESP32:** it sends the chip's temperature. The switch works with the LED of most ESP32 and ESP32-C3 boards. Other boards wire their LED in another way or have a color LED, which stays dark. The log shows each command.
- **ESP8266:** it sends the supply voltage, and the switch turns on the blue LED. Leave the A0 pin unconnected, because the voltage is measured there.
- **D1 mini and ESP-01:** they have no button. Connect GPIO0 (**D3** on the D1 mini) to GND for a moment instead.
- The oldest ESP-01 boards have less than 1 MB of flash, which is too little.
:::

## What's next

- [Install a sensor](sensor.md) for temperature, light or a door, also from the browser.
- [Make your own device](devices.md), or start from one of the [examples](examples.md).
- [See what the ESP-NOW page can do](home-assistant.md) in Home Assistant.
- [Look after the bridge](bridge.md): updates, backup and its LED.
- [Print a case](enclosure.md) for it.

## If you don't have MQTT yet {#mqtt}

MQTT is how the bridge and Home Assistant talk to each other. The messages go through a small server, the broker, which Home Assistant can install for you.

1. Open **Settings > Devices & services**, select **Add integration** and search for MQTT.
2. Choose **Use the official Mosquitto Mqtt Broker app**. Home Assistant installs it and makes its own login.

If Home Assistant runs in a container, it has no apps. Run a broker such as [Mosquitto](https://mosquitto.org/download/) yourself, and enter its address and login instead.

## What is in the firmware

It is built by GitHub from the [public source code](https://github.com/shakogegia/espnow2mqtt), for each release. It contains no accounts or passwords, and it only contacts your Wi-Fi, Home Assistant, your MQTT broker and this website.

It also contains ESPHome and Espressif's Wi-Fi libraries, and as a whole it is under the GPL-3.0. [The list of its parts](../firmware/SOURCES.md) says where the source code of each one is.
