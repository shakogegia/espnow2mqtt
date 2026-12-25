# Boards

The bridge needs an ESP32 with Wi-Fi. A device can be an ESP32 or an [ESP8266](#esp8266). This table says which chips the code builds for.

| Chip | Bridge | Device in ESPHome | Device in Arduino |
|---|---|---|---|
| ESP32 | builds | builds | builds |
| ESP32-S3 | builds | builds | builds |
| ESP32-C3 | builds | builds | builds |
| ESP32-C6 | builds | builds | builds |
| ESP32-S2 | builds | builds | builds |
| ESP32-C2, C5, C61 | builds | builds | no example |
| ESP32-S31 | builds | builds, but not the battery example | no example |
| ESP8266 | can't be the bridge | builds | builds |

You can [print a case](enclosure.md) for the bridge.

You can install the bridge [from your browser](flash.md) on all of these except the S31 and the ESP8266. The [test device](flash.md#test-device) also installs on an ESP8266.

In ESPHome, set your chip with `variant`, under `esp32:` in the config. With the Arduino examples, name it with `-e`, such as `-e esp32-s3`.

## ESP8266

Boards such as the NodeMCU, the D1 mini and the ESP-01 can be devices, with the same encryption and pairing as an ESP32. [Make a device](devices.md#esp8266) lists the examples.

- **Deep sleep needs a wire** from D0 (GPIO16) to RST. Connect it after you flash the board, then take the power off and on. Take the wire off again before you flash the next time. An ESP-01 doesn't bring out GPIO16, so use it on mains power.
- **It sleeps for about 3 hours at most.**
- **No pin wakes it.** A button or contact from RST to GND does.
- **Pairing a sleeping device again** needs the power off and on. A reset looks like a normal wake to it.

## What doesn't work

- **ESP32 chips without Wi-Fi**, such as the ESP32-H2 and ESP32-P4. ESP-NOW uses the Wi-Fi radio.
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

## LED of the bridge

Many boards have a small LED built in, and Home Assistant can switch it on the bridge. You don't connect anything. The bridge only needs the number of the LED, because the board's maker has wired it to one of the chip's pins (GPIO), and each board uses another one:

| Board of the bridge | LED's pin | Lights up when the pin is |
|---|---|---|
| ESP32-C3 SuperMini | 8 | low |
| Seeed Studio XIAO ESP32-C6 | 15 | low |
| Seeed Studio XIAO ESP32-S3 | 21 | low |
| Many ESP32 boards, such as the DOIT DevKit V1 | 2 | high |

If your board isn't in the table, look in its pinout picture or its documentation for `LED` or `LED_BUILTIN` with a GPIO number. Some boards have no LED that the chip can switch.

### A bridge from the browser

1. On the **ESP-NOW** page, click the pencil on the bridge's card, and then **Set up** next to **Built-in LED**. In 0.8.0 and 0.8.1, click the LED icon on the card instead. You see this if the bridge and the integration are both 0.8.0 or later, and the bridge is also under **ESPHome** in Home Assistant.
2. Enter the number from the table and click **Blink and save**. The LED blinks three times, and the bridge saves the pin.
3. The page asks if the LED is off now. If it is on, click **No, it's on**, and the bridge turns the switch around. In 0.8.0 and 0.8.1, tick **Reversed** instead, for an LED that lights up when its pin is low.

If the bridge says that its flash memory needs a pin that worked before, it has 0.8.0 or 0.8.1. Update it, or remove the pin, restart the bridge and enter the pin again.

The bridge refuses pins that its flash memory, USB, serial port or BOOT button need. It can't know what else is on your board, so use only the number of the LED. If a pin makes the bridge restart, it forgets that pin and starts as before.

### A bridge from your own YAML

Add `led_pin` under `espnow2mqtt`. For an ESP32-C3 SuperMini:

```yaml
espnow2mqtt:
  led_pin:
    number: GPIO8
    inverted: true
    ignore_strapping_warning: true
```

`inverted: true` is for an LED that lights up when its pin is low. `ignore_strapping_warning: true` hides a warning from ESPHome about pins that the chip reads when it starts, such as GPIO8 on an ESP32-C3. The LED that is already on the board is fine there.

### The switch

The bridge's page in Home Assistant then has a switch named **LED**. It is off at first, and keeps its state after a restart. If it does the opposite of what it says, enter the pin again and answer the question about the LED, or change `inverted` in the YAML. To remove it, click **Remove** where you entered the pin or take the lines out of the YAML.

### What it shows by itself

Once the bridge knows the LED, it also tells you what is wrong when Home Assistant can't:

| The LED | Meaning |
|---|---|
| Blinks fast | No Wi-Fi. Check the router, or [connect the bridge again](flash.md#_2-connect-it-to-wi-fi) |
| Flashes twice, then pauses | Wi-Fi works, but MQTT doesn't. Check that your MQTT broker runs |
| Blinks slowly | A new device can pair now |

It waits 15 seconds before it shows a missing connection. Otherwise it does what the switch says.

A power LED, often red, is always on, because no pin controls it. Color LEDs, as on many ESP32-S3 and ESP32-C6 boards, don't work with this yet.

## Wake pins

An Arduino device can sleep until one of several pins changes: `device.sleep({.pins = {...}})`. After the wake, `device.woke_on(pin, HIGH)` says if it was this pin, even if a short press is already over. [`examples/remote`](../examples/remote/src/main.cpp) is a remote control with four buttons.

A chip wakes when a pin reaches a level, not when it changes. So the library makes each pin wait for the level that it doesn't have now. Some chips can't combine all levels:

| | What the pins can wait for |
|---|---|
| ESP32-C2, C3, C5, C6, C61, S31 | Each pin has its own level, in any mix |
| ESP32-S2, ESP32-S3 | Any number of pins for one level, and one more pin for the other |
| ESP32 | Any number of pins for high, and one for low. Without any for high, two for low |

If the levels don't fit, the first pins in your list go first. The log names each pin that can't wake the chip this time, and the next sleep tries again. A sleep without a time limit then ends after a minute.

**Connect buttons between the pin and 3V3, with `Pull::Down`.** Then all of them wait for high, which every chip can do with any number. On the ESP32, GPIO 34 to 39 have no pull of their own, so they need a resistor.

The ESP32-C2 keeps nothing in memory while it sleeps. There, `woke_on()` compares with the level that the pin has after the start, so it can miss a short press.

An ESP8266 can't wake from a pin at all, only after a time or from its RST pin.

## Tips

- Devices search for the bridge again when your router changes its Wi-Fi channel, and that costs battery. A fixed 2.4 GHz channel in the router avoids it.
- To save battery, pick a board with a low current in deep sleep. Power LEDs and voltage regulators on development boards can use more than the sleeping chip.
- If the serial monitor stays empty with an Arduino example, the USB connector probably goes straight to the chip. Turn on the `build_flags` line in the example's `platformio.ini`.

## Limits of one bridge

One bridge holds up to 32 devices, with up to 64 entities each. It caches up to 64 Home Assistant states for them. For more devices, or for places that one bridge can't reach, [add another bridge](install.md#add-another-bridge). A [relay](devices.md#extend-the-range) also extends the range, but it counts as one of the 32.
