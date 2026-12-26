# Install with ESPHome

Here you build the bridge and a first device in ESPHome. Use this page if you want your own config, or have no computer with Chrome or Edge. It's easier to [install from your browser](flash.md).

You need:

- Two ESP32 boards. Any ESP32 with Wi-Fi will do, and they don't have to be the same. See [Boards](boards.md).
- A USB cable that carries data.
- Home Assistant with the MQTT integration. If you don't have it yet, [add it first](flash.md#mqtt).
- ESPHome 2026.12 or later, for example as the Home Assistant app.

If something doesn't work, please [report it](https://github.com/shakogegia/espnow2mqtt/issues).

## 1. Flash the bridge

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

## 2. Add a first device

1. In ESPHome, create another device and replace its config with this. Set `variant` again.

   ```yaml
   esphome:
     name: my-sensor
     friendly_name: My sensor

   esp32:
     variant: esp32
     framework:
       type: esp-idf

   external_components:
     - source: github://shakogegia/espnow2mqtt@main
       refresh: 0s
       components: [espnow2mqtt_device]

   logger:

   espnow2mqtt_device:

   sensor:
     - platform: internal_temperature
       name: Chip temperature
   ```

2. Connect the second board over USB and choose **Install**.
3. On the bridge's page in Home Assistant, turn on **Pair new devices**. It stays on for 2 minutes.
4. Hold the device within about a meter of the bridge.

**My sensor** appears in Home Assistant with its temperature. Everything that you add with a `name` shows up there too. If it doesn't, see [A device doesn't pair](pairing.md#a-device-doesn-t-pair).

ESPHome shows this device as offline. That is normal, because it has no Wi-Fi. You update it over USB, or [from the ESP-NOW page](updates.md) once you set that up.

This device is the shortest one possible, so it has no way to [pair again](pairing.md#pair-a-device-again), for example with another bridge. The [examples](devices.md#what-a-device-can-be) use the BOOT button of the board for that. Start from one of them for a device that you want to keep.

## Next steps

- [Make a device](devices.md) with your own sensors, switches and buttons, or one that runs on a battery.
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
