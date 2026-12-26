# A bridge over Wi-Fi, with ESPHome

You build this bridge in ESPHome, and it reaches Home Assistant over your Wi-Fi. If you don't need your own config, it's easier [from the browser](flash.md). [Set up a bridge](bridges.md) compares the ways.

You need:

- An ESP32 with Wi-Fi. See [Supported boards](boards.md).
- A USB cable that carries data.
- Home Assistant with the [MQTT integration](start.md#mqtt).
- ESPHome 2026.12 or later, for example as the Home Assistant app.

If something doesn't work, please [report it](https://github.com/shakogegia/espnow2mqtt/issues).

## 1. Install the bridge {#flash-the-bridge}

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

## 2. Check it in Home Assistant

Home Assistant now shows a device named **ESP-NOW Bridge** under the MQTT integration. If it doesn't, see [Troubleshooting](troubleshooting.md).

Home Assistant may also offer the same board as a new ESPHome device. Select **Ignore**. Your devices come through MQTT, and ESPHome would show only the bridge itself.

## Next steps

- [Make a first device with ESPHome](esphome.md#first-device).
- [Add the ESP-NOW page](home-assistant.md) to Home Assistant, to pair devices there and let them run actions.
- [Back up the bridge's keys](backup.md#back-up-the-bridge-s-keys), so that a new board can take over.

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
