# Boards

Nothing has run on a real board yet. This page says what the code is written and built for.

| | Bridge | Device |
|---|---|---|
| Chip | ESP32-C3 | Any ESP32 with Wi-Fi |
| Built automatically for | ESP32-C3 | ESP32-C3 |
| Power | Always on | Mains or battery |
| Joins your Wi-Fi | Yes | No |

The examples are set up for the `esp32-c3-devkitm-1` board. Any ESP32-C3 board should do, but its LED and buttons can be on other pins.

## What doesn't work

- **ESP32 chips without Wi-Fi**, such as the ESP32-H2. ESP-NOW uses the Wi-Fi radio.
- **ESP8266.** It is on the roadmap.
- **Other ESP-NOW products.** Devices must use this project's packet format.

## Before you buy

- To save battery, pick a board with a low current in deep sleep. Power LEDs and voltage regulators on development boards can use more than the sleeping chip.
- An ESP32-C3 can wake from deep sleep only on GPIO 0 to 5. Connect a button or contact to one of those.
- If the USB connector goes straight to the C3, the serial monitor may stay empty. Turn on the `build_flags` line in the example's `platformio.ini`.

## Limits of one bridge

One bridge holds up to 32 devices, with up to 64 entities each. It caches up to 64 Home Assistant states for them.
