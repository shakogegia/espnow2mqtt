# A bridge over Wi-Fi, with ESPHome

This bridge joins your Wi-Fi and reaches Home Assistant over it. You build it in ESPHome, with your own config. [Set up a bridge](bridges.md) compares this with USB and the browser.

You need [what every setup needs](start.md#what-you-need), with MQTT in Home Assistant, and ESPHome 2026.12 or later.

## 1. Install the bridge {#flash-the-bridge}

1. In ESPHome, select **Create device** and **Create new project**. Choose your board, or the generic one for its chip, such as **Generic ESP32 Board**. Enter a name and your Wi-Fi. ESPHome then shows the config. Select the eye above it, so that you see the `key` under `api`, and copy the key somewhere. You need it in step 4.
2. Replace the whole config with [`bridge.yaml`](https://github.com/shakogegia/espnow2mqtt/blob/stable/firmware/bridge.yaml). GitHub has a copy button at the top right of the file.
3. Set `variant`, under `esp32:`, to the chip of your board, in lowercase and without the dash. An ESP32-S3 is `esp32s3`, and a plain ESP32 is `esp32`. The name is printed on the metal cover of the chip. If you pick the wrong one, the installation stops and names the right one.
4. Save it. Open **Secrets** in ESPHome's menu with the three dots, and add these lines. `wifi_ssid` and `wifi_password` are there already if you entered your Wi-Fi in step 1.

   ```yaml
   wifi_ssid: "your Wi-Fi name"
   wifi_password: "your Wi-Fi password"
   api_encryption_key: "the key from step 1"
   mqtt_broker: "192.0.2.1"
   mqtt_username: "your MQTT user"
   mqtt_password: "your MQTT password"
   ```

   `mqtt_broker` is the IP address of your broker. With the Mosquitto app, that is the address of Home Assistant, and any Home Assistant user can log in.

5. Connect the board to your computer over USB, select **Install** and then **Plug into this computer**. Later updates go over Wi-Fi.

## 2. Add it to Home Assistant

<!--@include: ./parts/add-wifi.md-->

The same board is also listed under **ESPHome**. Add it there too, with the key from step 1. Home Assistant then keeps a [backup](backup.md) of your devices, so that a new board can take over if this one breaks. The devices themselves come [through MQTT](integration.md#mqtt-or-esphome).

## A broker with TLS {#tls}

The bridge sends its MQTT login and the states of your devices without encryption, as most things in a home network do. Whoever can read the traffic between the bridge and the broker can read them too. If your broker has a port with TLS, add the port and the certificate under `mqtt:` in the config:

```yaml
mqtt:
  port: 8883
  certificate_authority: |
    -----BEGIN CERTIFICATE-----
    The certificate that signed the one of your broker
    -----END CERTIFICATE-----
```

- **`certificate_authority`** is the certificate that signed your broker's certificate. That is the broker's own certificate if it signed itself. With a certificate from a public authority such as Let's Encrypt, write `tls: true` instead, and the bridge trusts the authorities that ESPHome brings along.
- **`mqtt_broker`**, in your secrets, has to be a name that the certificate is for. The bridge refuses a certificate for another name, so the IP address only works if the certificate lists it.

A broker that only takes WebSockets works the same way, with `transport: ws`, or `transport: wss` with TLS. [ESPHome's MQTT page](https://esphome.io/components/mqtt/) has all the options.

A bridge [from the browser](flash.md) can't do either, because its ready firmware has neither TLS nor WebSockets for MQTT. If the MQTT integration of Home Assistant uses a certificate or WebSockets, build the bridge in ESPHome, as on this page.

## What's next

<!--@include: ./parts/next.md-->
