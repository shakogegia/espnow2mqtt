# Supported boards

What counts is the chip on the board, not its name or brand. The bridge needs an ESP32 with Wi-Fi. A device can be an ESP32 or an [ESP8266](#esp8266). The list isn't complete: [other boards](#other-boards) with these chips are likely to work too.

| Chip | Bridge | Device in ESPHome | Device in Arduino |
|---|---|---|---|
| ESP32 | Yes | Yes | Yes |
| ESP32-S2, S3 | Yes | Yes | Yes |
| ESP32-C3, C5, C6 | Yes | Yes | Yes |
| ESP32-C2, C61 | Yes | Yes | No example |
| ESP32-S31 | Only with ESPHome | Yes, but not the battery example | No example |
| ESP8266 | No | Yes | Yes |

## Which board for the bridge? {#bridge-board}

Any ESP32 with Wi-Fi works. What makes the difference is the antenna, because all your devices have to reach the bridge. It helps with both ESP-NOW and Wi-Fi, which use the same radio.

| | Antenna | As a bridge | For example |
|---|---|---|---|
| 1 | External, on a socket | Reaches farthest | An ESP32-S3 or ESP32 development board with a socket, or a [Seeed XIAO ESP32-C6](#antenna-pin) with an antenna |
| 2 | Full size, printed on the board | Good for most homes | Most development boards of normal size, with an ESP32, an ESP32-S3 or an ESP32-C6 |
| 3 | A tiny one on a very small board | Works, but reaches less far, and [some send badly at full power](#small-boards). Better for a device | An ESP32-C3 SuperMini |

An external antenna has to be made for 2.4 GHz and fit the socket. You can [print a case](enclosure.md#external-antenna) that holds it.

::: warning A strong antenna can send too much
In the EU, and in many other countries, the limit is 20 dBm (100 mW), and the gain of the antenna counts too. The bridge already sends with up to 20 dBm. With an antenna of 5 dBi, that can become 25 dBm, which is over the limit. So take an antenna with a low gain. A better place for the bridge or a [relay](relay.md) also gives you more range.

You can lower the power only for a bridge on Wi-Fi that you [build in ESPHome](bridges.md). Take the gain off the 20 dBm, such as `output_power: 15dB` for 5 dBi, and add that line under `wifi:`. The ready firmware and a bridge on a cable have no setting for it.
:::

If you have a small board already and all your devices have a good signal on the **ESP-NOW** page, keep it. You can [move to another board](backup.md#replace-a-broken-bridge) later without pairing your devices again.

**For a bridge on a USB cable**, an extension cable helps too. It takes the bridge away from the computer and its USB 3 ports, which disturb the radio.

### Boards with a built-in antenna and a socket {#antenna-pin}

Some boards use the socket only after the firmware switches a pin, such as the Seeed Studio XIAO ESP32-C6 and the Waveshare ESP32-C5-Zero. Connect the antenna while the board has no power, and then tell the bridge:

1. On the **ESP-NOW** page, select **[Settings](bridge.md#settings)** on the bridge's card, and then **Set up** next to **Antenna**.
2. Choose your board and the antenna.
3. Click **Try and save**.

The bridge tries the antenna for a few seconds. If Home Assistant can't reach the bridge with it, the bridge goes back to the one before within a minute. To see which antenna is better, compare the signal of your devices on the page.

On a XIAO ESP32-C6, choose the board also for the built-in antenna. Without it, [both antennas are much weaker](https://forum.seeedstudio.com/t/xiao-esp32c6-switching-between-builtin-and-external-antenna/276374).

If your board isn't in the list, choose **Another board** and enter the number of the pin from its documentation.

**For a [bridge built in ESPHome](bridges.md)**, add the pins to its config instead. For a XIAO ESP32-C6, with the pins from [Seeed's documentation](https://wiki.seeedstudio.com/xiao_esp32c6_getting_started/):

```yaml
switch:
  - platform: gpio
    id: antenna_control      # low lets GPIO14 choose
    pin: GPIO3
    restore_mode: ALWAYS_OFF
  - platform: gpio
    id: external_antenna     # high is the socket
    pin: GPIO14
    restore_mode: ALWAYS_ON
```

The same lines work for a device.

## If your board isn't listed {#other-boards}

There are far more boards than this page can list. If yours has one of the chips above, it will probably work. The chip's name is printed on its metal cover, and the [installer](flash.md) also finds it out.

To try a board, install the [bridge](flash.md) or the [test device](test-device.md) on it from the browser. That needs no config.

### Boards that we have tried {#tried}

| Board | What it does |
|---|---|
| ESP32-C3 SuperMini | A bridge, over Wi-Fi and over USB. A device with values, a button, an LED, and updates over ESP-NOW |
| ESP32-C6, with an external antenna | A bridge that took over from another one, with all its devices |
| ESP32-S3, LilyGO T7-S3 | A relay, with two LEDs and its battery level. A device on a battery that sleeps, and wakes from a pin |
| ESP8266, NodeMCU from AZ-Delivery | A device with values, a button, an LED, and updates over ESP-NOW. A relay |

[What we tested on them](hardware-test.md) has the details. **Did yours work, or not? [Tell us](https://github.com/shakogegia/espnow2mqtt/issues/new?template=board.yml)**, and we add it here.

## Choose the chip in a config {#chip}

In ESPHome, set your chip with `variant`, under `esp32:` in the config. With the Arduino examples, name it with `-e`, such as `-e esp32-s3`.

## ESP8266

Boards such as the NodeMCU, the D1 mini and the ESP-01 can be devices, with the same encryption and pairing as an ESP32. [Examples](examples.md#esp8266) lists the ones for them.

- **Deep sleep needs a wire** from D0 (GPIO16) to RST. Connect it after you flash the board, then take the power off and on. Take the wire off again before you flash the next time. An ESP-01 doesn't bring out GPIO16, so use it on mains power.
- **It sleeps for about 3 hours at most.**
- **No pin wakes it.** A button or contact from RST to GND does.
- **Pairing a sleeping device again** needs the power off and on. A reset looks like a normal wake to it.
- **Updates over ESP-NOW are risky.** It can't go back to its old firmware, so a bad update leaves it dead until you connect it over USB. They are off, and you can [turn them on](updates.md#esp8266).

## Small boards with a weak signal {#small-boards}

Some small boards distort their own signal when they send at full power. Then they hear the bridge, but the bridge doesn't hear them. We saw this on an ESP32-C3 SuperMini, and other people report it for the same kind of board. Not every one of them has the problem.

You don't have to set anything. A device on an ESP32 notices this by itself and sends with less power, and its log says so. A board with a good radio stays at full power. The bridge does the same, on Wi-Fi and on a cable. Its details on the **ESP-NOW** page then say **Transmit power: Low**.

Less power means less range. Our board arrived at the bridge with -71 dBm from only a meter away, which is enough for all packets and for updates. If the device is unreliable at its place, put a [relay](relay.md) between them, or take a board with a better antenna.

## What doesn't work

- **ESP32 chips without Wi-Fi**, such as the ESP32-H2 and ESP32-P4. ESP-NOW uses the Wi-Fi radio.
- **Other ESP-NOW products.** Devices must use this project's packet format.

## Limits of one bridge

One bridge holds up to 64 devices, or 32 before version 0.40.0, with up to 64 values and controls each. It caches up to 64 Home Assistant states for them. For more devices, or for places that one bridge can't reach, [add another bridge](another-bridge.md). A [relay](relay.md) also extends the range, but it counts as one of them.

How many really fit depends on the memory of the bridge's chip. These numbers come from a simulation with the bridge's own code:

- **Radio:** Values arrived in less than a second, also through relays and with new values every 2 seconds.
- **Power cut:** 32 devices were back within 30 seconds after the MQTT broker, also behind relays. 64 were too, but with many of them behind relays it took a bit more than a minute. The devices need version 0.37.0 for that. Older ones can take minutes behind relays.
- **Memory:** This is the real limit. A device with 10 sensors takes about 2 KB on the bridge, and one with 64 sensors about 5 KB.

The bridge's card on the [ESP-NOW page](home-assistant.md) shows its **Free memory**. From version 0.37.0, the bridge refuses a new device that would leave it too little. It needs about 34 KB of free memory for a device with 10 sensors, and about 60 KB for one with 64. Your other devices keep working. If you plan many devices with a lot of sensors, use two bridges.

## Pins

You need this if you connect something to the board yourself. The numbers are GPIO numbers, which most boards have printed next to the pin.

| | BOOT button | Pins that can wake the chip from deep sleep | Pins for analog sensors |
|---|---|---|---|
| ESP32 | 0 | 0, 2, 4, 12 to 15, 25 to 27, 32 to 39 | 32 to 39 |
| ESP32-S2, ESP32-S3 | 0 | 0 to 21 | 1 to 10 |
| ESP32-C2, ESP32-C3 | 9 | 0 to 5 | 0 to 4 |
| ESP32-C5 | 28 | 0 to 7 | 1 to 6 |
| ESP32-C6 | 9 | 0 to 7 | 0 to 6 |
| ESP32-C61 | 9 | 0 to 6 | 1, 3 to 5 |
| ESP32-S31 | 61 | 0 to 7 | 42 to 49 |

On some chips, more pins can measure, but not while the radio is on. ESPHome names such a pin in a warning.

The examples find the BOOT button of your chip by themselves. The battery examples wake on GPIO 4, which works on all of these chips. [Wake pins](arduino.md#wake-pins) explains how to use several.

For the LED on the bridge's board, see [LED of the bridge](led.md).
