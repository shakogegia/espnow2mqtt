# A bridge over Wi-Fi, with ESPHome

This bridge joins your Wi-Fi and reaches Home Assistant over it. You build it in ESPHome, with your own config. [Set up a bridge](bridges.md) compares this with USB and the browser.

You need:

- An ESP32 with Wi-Fi. See [Supported boards](boards.md).
- A USB cable that carries data. Many charging cables don't.
- ESPHome 2026.12 or later, for example as the Home Assistant app.
- Home Assistant with the [MQTT integration](start.md#mqtt).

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

## 2. Add it to Home Assistant

<!--@include: ./parts/add-wifi.md-->

If the same board is also listed under **ESPHome**, select **Ignore** there. Your devices come [through MQTT](integration.md#mqtt-or-esphome), and ESPHome would show only the bridge itself.

## What's next

<!--@include: ./parts/next.md-->
