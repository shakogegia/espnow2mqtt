# Boards

The bridge and the devices run on ESP32 chips with Wi-Fi. Nothing has run on a real board yet, so this table says which chips the code builds for.

| Chip | Bridge | Device in ESPHome | Device in Arduino |
|---|---|---|---|
| ESP32 | builds | builds | builds |
| ESP32-S3 | builds | builds | builds |
| ESP32-C3 | builds | builds | builds |
| ESP32-C6 | builds | builds | builds |
| ESP32-S2 | builds | builds | builds |
| ESP32-C2, C5, C61 | builds | builds | no example |
| ESP32-S31 | builds | builds, but not the battery example | no example |

You can install the bridge [from your browser](flash.md) on all of these except the S31.

In ESPHome, set your chip with `chip` at the top of the config. With the Arduino examples, name it with `-e`, such as `-e esp32-s3`.

## What doesn't work

- **ESP32 chips without Wi-Fi**, such as the ESP32-H2 and ESP32-P4. ESP-NOW uses the Wi-Fi radio.
- **ESP8266.** Support is planned for later.
- **Other ESP-NOW products.** Devices must use this project's packet format.

## Pins

| | BOOT button | Pins that can wake the chip from deep sleep |
|---|---|---|
| ESP32 | 0 | 0, 2, 4, 12 to 15, 25 to 27, 32 to 39 |
| ESP32-S2, ESP32-S3 | 0 | 0 to 21 |
| ESP32-C3 | 9 | 0 to 5 |
| ESP32-C6 | 9 | 0 to 7 |
| ESP32-S31 | 61 | 0 to 7 |

The examples find the BOOT button of your chip by themselves. The battery examples wake on GPIO 4, which works on all of these chips. Some boards have no LED, or have it on another pin.

## Tips

- Devices search for the bridge again when your router changes its Wi-Fi channel, and that costs battery. A fixed 2.4 GHz channel in the router avoids it.
- To save battery, pick a board with a low current in deep sleep. Power LEDs and voltage regulators on development boards can use more than the sleeping chip.
- If the serial monitor stays empty with an Arduino example, the USB connector probably goes straight to the chip. Turn on the `build_flags` line in the example's `platformio.ini`.

## Limits of one bridge

One bridge holds up to 32 devices, with up to 64 entities each. It caches up to 64 Home Assistant states for them.
