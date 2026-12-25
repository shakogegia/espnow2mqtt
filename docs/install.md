# Install with ESPHome

The easy way is to [install from your browser](flash.md). Use this page if you want your own config, or have no computer with Chrome or Edge.

You flash one ESP32 as the bridge, and one more for each device. Both steps happen in ESPHome.

You need:

- Two ESP32 boards. Any ESP32 with Wi-Fi will do, and they don't have to be the same. See [Boards](boards.md).
- A USB cable that carries data.
- Home Assistant with an MQTT broker, such as the Mosquitto add-on, and the MQTT integration.
- ESPHome 2026.12 or later, for example as the Home Assistant add-on.

The code hasn't run on real boards yet, so expect problems, and please [report them](https://github.com/shakogegia/espnow2mqtt/issues).

## 1. Flash the bridge

1. In ESPHome, create a new device. Skip the installation, open its config and copy the `key` under `api` somewhere. You need it in step 4.
2. Replace the whole config with [`bridge.yaml`](https://github.com/shakogegia/espnow2mqtt/blob/main/firmware/bridge.yaml). GitHub has a copy button at the top right of the file.
3. Set `chip` at the top to the chip of your board, in lowercase and without the dash. An ESP32-S3 is `esp32s3`, and a plain ESP32 is `esp32`. The name is printed on the metal cover of the chip. If you pick the wrong one, the installation stops and names the right one.

4. Open ESPHome's **Secrets** and add these lines. `wifi_ssid` and `wifi_password` are often there already.

   ```yaml
   wifi_ssid: "your Wi-Fi name"
   wifi_password: "your Wi-Fi password"
   api_encryption_key: "the key from step 1"
   mqtt_broker: "192.0.2.1"
   mqtt_username: "your MQTT user"
   mqtt_password: "your MQTT password"
   ```

   `mqtt_broker` is the IP address of your broker. With the Mosquitto add-on, that is the address of Home Assistant, and any Home Assistant user can log in.

5. Connect the board over USB and choose **Install**. Later updates go over Wi-Fi.

Home Assistant now shows a device named **ESP-NOW Bridge** under the MQTT integration. If it doesn't, see [Troubleshooting](troubleshooting.md).

Home Assistant may also offer the same board as a new ESPHome device. Select **Ignore**. Your devices come through MQTT, and ESPHome would show only the bridge itself.

## 2. Add a first device

1. In ESPHome, create another device and replace its config with this. Set `chip` again.

   ```yaml
   substitutions:
     chip: esp32

   esphome:
     name: my-sensor
     friendly_name: My sensor

   esp32:
     variant: ${chip}
     framework:
       type: esp-idf

   external_components:
     - source: github://shakogegia/espnow2mqtt@main
       components: [espnow2mqtt_device]

   logger:

   espnow2mqtt_device:
     sensors: [chip_temperature]

   sensor:
     - platform: internal_temperature
       id: chip_temperature
       name: Chip temperature
   ```

2. Connect the second board over USB and choose **Install**.
3. On the bridge's page in Home Assistant, turn on **Pair new devices**. It stays on for 2 minutes.
4. Hold the device within about a meter of the bridge.

**My sensor** appears in Home Assistant with its temperature. **Last pairing result** on the bridge's page says what happened if it doesn't.

ESPHome shows this device as offline. That is normal, because it has no Wi-Fi. You update it over USB, or [through the bridge](updates.md) once you set that up.

## Back up the bridge's keys

This is optional, and only for a bridge from your own YAML. For one from the browser, [Home Assistant does it](home-assistant.md#backup-of-the-bridge). With a backup key, a new board can take over when the bridge dies, and you don't have to pair every device again.

1. Make a key of 32 random bytes with `openssl rand -base64 32`, for example in Home Assistant's Terminal add-on. The bridge refuses a password.
2. Add it to ESPHome's **Secrets** as `backup_key: "the key"`, and keep a copy outside Home Assistant.
3. At the end of the bridge's config, remove the `#` in front of `backup_key: !secret backup_key`. Keep the two spaces before it.
4. Install the bridge again.

**Backup** on the bridge's page now shows how many devices are saved, or `None yet` before you pair one. The backup is encrypted and stored on your MQTT broker.

If the bridge dies, see [Replace a broken bridge](troubleshooting.md#replace-a-broken-bridge).

## Add another bridge

A second bridge helps if one can't reach every device, or if you have more than 32. If only a few devices are out of range, a [relay](devices.md#extend-the-range) may be enough. Install it like the first one, on the same MQTT server. Update the first bridge before that, because version 0.2.0 and older don't answer the new one. It sees that the name `bridge` is taken, calls itself `bridge_` plus the end of its MAC address, and appears in Home Assistant as **ESP-NOW Bridge bridge_…**.

If you build it from YAML, give it a name of your own:

```yaml
esphome:
  name: garage-bridge

espnow2mqtt:
  name: garage
```

A device belongs to the bridge that paired it last. To move one, [pair it again](troubleshooting.md#pair-a-device-again) with the other bridge. Its entities in Home Assistant stay the same.

You can give each bridge a readable name on the [ESP-NOW page](home-assistant.md). That changes only what Home Assistant shows.

Each bridge makes its own [backup](design.md#backup) under its name. A board that replaces a dead bridge needs the same name and the same backup key. For a bridge from the browser with a name other than `bridge`, run the ESPHome action `set_name` in Home Assistant on the new board, before you pair anything with it.

## Next steps

- [Make a device](devices.md) with your own sensors, switches and buttons, or one that runs on a battery.
- [Add the ESP-NOW page](home-assistant.md) to Home Assistant, to pair devices there and let them run actions.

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
ESPHOME_DATA_DIR=$PWD/build/esphome build/esphome-venv/bin/esphome -s source ../components -s chip esp32 run firmware/bridge.yaml
```

This uses the code in your copy instead of the code on GitHub.
