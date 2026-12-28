# LED of the bridge

Many boards have a small LED built in. The bridge can use it to [show what is wrong](#what-it-shows-by-itself), and Home Assistant can switch it. You don't connect anything. The bridge only needs the number of the pin that the LED is wired to, and each board uses another one:

| Board of the bridge | LED's pin | Lights up when the pin is |
|---|---|---|
| ESP32-C3 SuperMini | 8 | low |
| Seeed Studio XIAO ESP32-C6 | 15 | low |
| Seeed Studio XIAO ESP32-S3 | 21 | low |
| Many ESP32 boards, such as the DOIT DevKit V1 | 2 | high |

Many newer boards have a color LED instead, also called RGB LED or WS2812. The bridge uses it too, in a dim white:

| Board of the bridge | Color LED's pin |
|---|---|
| ESP32-S3-DevKitC-1 and similar boards | 48, or 38 on version 1.1 |
| ESP32-C6-DevKitC-1 | 8 |
| ESP32-C5-DevKitC-1 | 27 |
| ESP32-C3-DevKitM-1 and DevKitC-02 | 8 |
| ESP32-S2-Saola-1 | 18 |

If your board isn't in the tables, look in its pinout picture for `LED`, `LED_BUILTIN` or `RGB` with a GPIO number. A power LED, often red, is always on. An ESP32-C2 and an ESP32-C61 can't control a color LED.

## A bridge from the browser {#led-browser}

The bridge has to be [added to Home Assistant](integration.md) with the integration. [Update](bridge.md#updates) both if they are older than 0.8.2.

1. On the **ESP-NOW** page, select **[Settings](bridge.md#settings)** on the bridge's card, and then **Set up** next to **Built-in LED**.
2. Enter the number from the table. For a color LED, select **It is a color LED**, which needs a bridge that is newer than 0.11.0.
3. Click **Blink and save**. The LED blinks three times.
4. The page asks if the LED is off now. If it is on, click **No, it's on**, and the bridge turns the switch around.

The bridge refuses pins that its flash memory, USB, serial port or BOOT button need. It can't know what else is on your board, so use only the number of the LED. If a pin makes the bridge restart, it forgets that pin and starts as before.

## A bridge built in ESPHome {#led-yaml}

Add `led_pin` under `espnow2mqtt`. For an ESP32-C3 SuperMini:

```diff
 espnow2mqtt:
+  led_pin:
+    number: GPIO8
+    inverted: true
+    ignore_strapping_warning: true
```

`inverted: true` is for an LED that lights up when its pin is low. `ignore_strapping_warning: true` hides a warning from ESPHome about pins that the chip reads when it starts, such as GPIO8 on an ESP32-C3. The LED that is already on the board is fine there.

For a color LED, use this line instead, with the number of your board:

```diff
 espnow2mqtt:
+  color_led_pin: GPIO48
```

## The switch

The bridge's page in Home Assistant then has a switch named **LED**. It is off at first, and keeps its state after a restart. If it does the opposite of what it says, enter the pin again and answer the question about the LED, or change `inverted` in the YAML. To remove it, click **Remove** where you entered the pin, or take the lines out of the YAML.

## What it shows by itself

Once the bridge knows the LED, it also tells you what is wrong when Home Assistant can't:

| The LED | Meaning |
|---|---|
| Blinks fast | No Wi-Fi. Check the router, or [connect the bridge again](flash.md#_2-connect-it-to-wi-fi). For a bridge on a USB cable: Home Assistant doesn't have its port open |
| Flashes twice, then pauses | Wi-Fi or the cable works, but MQTT doesn't. Check that your MQTT broker runs |
| Blinks slowly | A new device can pair now |

It waits 15 seconds before it shows a missing connection. Otherwise it does what the switch says.
