# Convert an existing ESPHome config

Paste the config of a device that is on Wi-Fi, and you get the one for the bridge. It shows every line that changes, and says what is left for you to do.

**Your config stays in your browser.** This page doesn't send it anywhere and doesn't store it, so passwords in it are safe.

<ConvertConfig />

## What comes next

1. Keep a copy of your old config, in case you want to go back to Wi-Fi.
2. Put the new one into ESPHome, and [install it over USB](esphome.md#_2-install-it). ESPHome checks it first, and names the line if something is wrong.
3. [Pair the device](esphome.md#_3-pair-it) with your bridge.

A good addition is [a button to pair it again](esphome.md#pair-button). If the device sleeps between its reports, [Run on a battery](battery.md) has what saves the most power.

## Good to know

- Your device got new versions over Wi-Fi before. To get them [over ESP-NOW](updates.md), it needs the public key of your Home Assistant. On the **ESP-NOW** page, select **Pair new device**, **Create it in ESPHome** and **Get the lines for its YAML**, and open this page from there. Then an ESP32 gets the key by itself.
- Everything else stays as it is, with your comments, the order of the lines, lambdas and `!secret`.
- On Wi-Fi, the password kept strangers away from the device. Over ESP-NOW, a new device takes the first bridge that answers. So for a device that opens a door or belongs to an alarm, the page asks you for a [pairing code](pairing.md#code).
- The page sees only what you paste. If your config takes in other files with `!include`, it says so.
- It follows the rules in [Connect an ESPHome device](esphome.md#change), where you can also read how to do it by hand.
- Did it get something wrong? [Report it](https://github.com/shakogegia/espnow2mqtt/issues/new/choose), but take your passwords out first.
