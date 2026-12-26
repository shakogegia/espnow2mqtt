# Install a bridge with ESPHome

Here you build the bridge in ESPHome, for a connection [over Wi-Fi](#wi-fi) or [over USB](#usb). Use this page if you want your own config, or have no computer with Chrome, Edge or Firefox. Otherwise it's easier to install from the browser, which works for both, too. [Set up a bridge](bridges.md) compares them.

You need:

- An ESP32 with Wi-Fi. See [Supported boards](boards.md).
- A USB cable that carries data.
- Home Assistant with the [MQTT integration](start.md#mqtt).
- ESPHome 2026.12 or later, for example as the Home Assistant app.

If something doesn't work, please [report it](https://github.com/shakogegia/espnow2mqtt/issues).

## A bridge on Wi-Fi {#wi-fi}

1. In ESPHome, create a new device. Skip the installation, open its config and copy the `key` under `api` somewhere. You need it in step 4.
2. Replace the whole config with [`bridge.yaml`](https://github.com/shakogegia/espnow2mqtt/blob/main/firmware/bridge.yaml). GitHub has a copy button at the top right of the file.
3. Set `variant`, under `esp32:`, to the chip of your board, in lowercase and without the dash. An ESP32-S3 is `esp32s3`, and a plain ESP32 is `esp32`. The name is printed on the metal cover of the chip. If you pick the wrong one, the installation stops and names the right one.

4. Open ESPHome's **Secrets** and add these lines. `wifi_ssid` and `wifi_password` are often there already.

   ```yaml
   wifi_ssid: "your Wi-Fi name"
   wifi_password: "your Wi-Fi password"
   api_encryption_key: "the key from step 1"
   mqtt_broker: "192.0.2.1"
   mqtt_username: "your MQTT user"
   mqtt_password: "your MQTT password"
   ```

   `mqtt_broker` is the IP address of your broker. With the Mosquitto app, that is the address of Home Assistant, and any Home Assistant user can log in.

5. Connect the board over USB and choose **Install**. Later updates go over Wi-Fi.

Home Assistant now shows a device named **ESP-NOW Bridge** under the MQTT integration. If it doesn't, see [Troubleshooting](troubleshooting.md).

Home Assistant may also offer the same board as a new ESPHome device. Select **Ignore**. Your devices come through MQTT, and ESPHome would show only the bridge itself.

## A bridge on a USB cable {#usb}

1. In ESPHome, create a new device, skip the installation and open its config.
2. Replace the whole config with [`bridge-usb.yaml`](https://github.com/shakogegia/espnow2mqtt/blob/main/firmware/bridge-usb.yaml). It needs no secrets.
3. Set `chip`, under `substitutions:` at the top, to the chip of your board, such as `esp32s3`.
4. Connect the board over USB and choose **Install**.
5. [Connect it to Home Assistant](usb.md#_2-connect-it-to-home-assistant). From here on, it is the same as a bridge from the browser.

In a config of your own, `connection: usb` is the important line:

```yaml
logger:

espnow:
  channel: 1

espnow2mqtt:
  connection: usb
```

- The bridge uses the port of ESPHome's log, so `logger:` has to be there. If the board's USB connector goes to a serial chip, such as a CP2102 or CH340, and the chip isn't an ESP32 or ESP32-C2, add `hardware_uart: UART0` under `logger:`.
- Remove `ota:` if you change anything else in the config. With it, Home Assistant offers the firmware from this website as an update, which replaces your own.
- To update it, install it again from ESPHome. While you do that, disable ESP-NOW under **Settings > Devices & services**, or plug the bridge into another computer. Otherwise both use the port.

## Next steps

- [Make a first device with ESPHome](esphome.md#first-device).
- [Add the ESP-NOW page](home-assistant.md) to Home Assistant, to pair devices there and let them run actions.
- [Back up the bridge's keys](bridge.md#back-up-the-bridge-s-keys), so that a new board can take over.

## From the command line

You can also build from a copy of the repo. You need `git`, `make`, Python 3, and [PlatformIO](https://platformio.org/install/cli) for the Arduino examples.

```
git clone https://github.com/shakogegia/espnow2mqtt.git
cd espnow2mqtt
cp firmware/secrets.example.yaml firmware/secrets.yaml
```

Fill in `firmware/secrets.yaml`, then build and flash the bridge:

```
make bridge CHIP=esp32
ESPHOME_DATA_DIR=$PWD/build/esphome build/esphome-venv/bin/esphome -s source ../components -s chip esp32 run firmware/bridge-chip.yaml
```

This uses the code in your copy instead of the code on GitHub.
