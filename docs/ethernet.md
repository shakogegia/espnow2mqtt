# A bridge on a network cable, with ESPHome

This bridge plugs into your router or switch with a network cable, and uses no Wi-Fi. You build it in ESPHome, for an ESP32 board with a network socket (Ethernet). For some boards, you can also [install it from the browser](ethernet-browser.md). [Set up a bridge](bridges.md) compares this with Wi-Fi and USB.

- **Its radio works only for your devices.** The bridge has a channel of its own, so your devices don't have to search for it when the router changes its channel.
- **It can be anywhere with a network socket**, such as in the middle of the home. If the board and your switch can do PoE, the network cable also brings the power.

You need [what every setup needs](start.md#what-you-need), with MQTT in Home Assistant, and ESPHome 2026.12 or later.

## 1. Install the bridge

1. In ESPHome, select **Create device** and **Create new project**, and choose your board. If it isn't listed, take the generic one for its chip, such as **Generic ESP32 Board**. ESPHome then asks for your Wi-Fi, which this bridge doesn't use. When ESPHome shows the config, select the eye above it, so that you see the `key` under `api`. Copy the key somewhere. You need it in step 5.
2. Replace the whole config with [`bridge-ethernet.yaml`](https://github.com/shakogegia/espnow2mqtt/blob/stable/firmware/bridge-ethernet.yaml). GitHub has a copy button at the top right of the file.
3. Set `variant`, under `esp32:`, to the chip of your board, in lowercase and without the dash. An ESP32-S3 is `esp32s3`, and a plain ESP32 is `esp32`.
4. If your board isn't a WT32-ETH01, replace the lines under `ethernet:` with [those of your board](#boards).
5. Save it. Open **Secrets** in ESPHome's menu with the three dots, and add these lines:

   ```yaml
   api_encryption_key: "the key from step 1"
   mqtt_broker: "192.0.2.1"
   mqtt_username: "your MQTT user"
   mqtt_password: "your MQTT password"
   ```

   `mqtt_broker` is the IP address of your broker. With the Mosquitto app, that is the address of Home Assistant, and any Home Assistant user can log in.

6. Connect the board to your computer over USB, select **Install** and then **Plug into this computer**. Some of these boards, such as the WT32-ETH01, have no USB port, and need a USB serial adapter the first time. Later updates go over the network cable.
7. Plug in the network cable.

## 2. Add it to Home Assistant

<!--@include: ./parts/add-wifi.md-->

The same board is also listed under **ESPHome**. Add it there too, with the key from step 1. Home Assistant then keeps a [backup](backup.md) of your devices, and you can [change the channel](bridge.md#its-wi-fi-channel) of the bridge from the **ESP-NOW** page. The devices themselves come [through MQTT](integration.md#mqtt-or-esphome).

## The lines for your board {#boards}

They come from [ESPHome's page about Ethernet](https://esphome.io/components/ethernet/), which has more boards.

**WT32-ETH01**, with an ESP32:

```yaml
ethernet:
  type: LAN8720
  mdc_pin: GPIO23
  mdio_pin: GPIO18
  clk:
    mode: CLK_EXT_IN
    pin: GPIO0
  phy_addr: 1
  power_pin: GPIO16
```

**Olimex ESP32-POE**, with an ESP32. The one with a WROVER module has `pin: GPIO0` under `clk:`.

```yaml
ethernet:
  type: LAN8720
  mdc_pin: GPIO23
  mdio_pin: GPIO18
  clk:
    mode: CLK_OUT
    pin: GPIO17
  phy_addr: 0
  power_pin: GPIO12
```

**LilyGO T-ETH-Lite**, with an ESP32:

```yaml
ethernet:
  type: RTL8201
  mdc_pin: GPIO23
  mdio_pin: GPIO18
  clk:
    mode: CLK_EXT_IN
    pin: GPIO0
  phy_addr: 0
  power_pin: GPIO12
```

**Waveshare ESP32-S3-ETH**, with an ESP32-S3:

```yaml
ethernet:
  type: W5500
  clk_pin: GPIO13
  mosi_pin: GPIO11
  miso_pin: GPIO12
  cs_pin: GPIO14
  interrupt_pin: GPIO10
  reset_pin: GPIO9
```

The board also needs an antenna that reaches your devices, because it still talks to them [over the air](boards.md#bridge-board). A metal case or a network cabinet around it takes most of the range.

## Its channel {#channel}

`connection: ethernet`, under `espnow2mqtt:`, is the important line. With `choose_channel: true`, a new bridge listens for the Wi-Fi networks around it, and takes the quietest of the channels 1, 6 and 11. Without it, it uses the one under `espnow:`.

[Its Wi-Fi channel](bridge.md#its-wi-fi-channel) says how to change it later. That needs the lines under `actions:` in the config, and the board under **ESPHome** in Home Assistant. A config from before version 0.48.0 needs them [copied again](https://github.com/shakogegia/espnow2mqtt/blob/stable/firmware/bridge-ethernet.yaml): with `seal_key`, the bridge tells Home Assistant which bridge it is.

## From Wi-Fi or USB to a network cable {#switch}

If your board has a network socket and is your bridge already, install the new config without erasing the board. It keeps its devices, and stays on the channel that it had.

With a new board, select **[Settings](bridge.md#settings)** on the card of your bridge on the **ESP-NOW** page, then **Replace**, and follow [the steps](backup.md#replace-a-broken-bridge). The new board gets your devices from the backup, and you don't pair them again.

**Did your board work, or not? [Tell us](https://github.com/shakogegia/espnow2mqtt/issues/new?template=board.yml)**, so that others can pick one.

## What's next

<!--@include: ./parts/next.md-->
