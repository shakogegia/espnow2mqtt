# Look after the bridge

The bridge needs little care. This page is about updates, the backup, a new board, a new computer for Home Assistant, and the LED.

## Updates

When there is a new version, Home Assistant offers it on the **ESP-NOW** page and on the bridge's own page. The bridge downloads it from this website. It keeps its Wi-Fi, its login and its devices. [What's new](changelog.md) lists what changed.

The bridge looks for a new version when it starts and every 6 hours. To look now, press **Check for updates** on the bridge's page. If nothing shows up after a few seconds, there is no new version, or the bridge couldn't reach this website, which its log says.

A bridge with version 0.8.1 or older doesn't have that button. Open **Settings > System > Updates** in Home Assistant instead, and select **Check for updates** at the top.

A [bridge on a USB cable](usb.md#updates) gets its updates from Home Assistant, over the cable. To look for one now, run the action `homeassistant.update_entity` on its **Firmware** entity.

To update a bridge from your own YAML, install it again in ESPHome.

::: warning Don't erase the board
You can also install a new version [from the browser](flash.md). If it asks, don't choose to erase the board. That deletes the paired devices, and only a [backup](#backup-of-the-bridge) brings them back.
:::

## Change the Wi-Fi

Connect the bridge to a computer over USB and use [Connect to Wi-Fi](https://shakogegia.github.io/espnow2mqtt/flash#_2-connect-it-to-wi-fi). It keeps its devices. For a bridge from your own YAML, change ESPHome's secrets and install it again.

## Backup of the bridge

The bridge keeps an encrypted backup of its devices on the MQTT broker. If the board breaks, [a new one takes over](#replace-a-broken-bridge), and you don't have to pair the devices again.

If you installed the bridge from the browser and use the ESP-NOW integration, there is nothing to set up. Home Assistant makes the key and keeps it in its own backups. The **ESP-NOW** page shows how many devices are saved, and says so if something is wrong with the backup. The bridge renews the backup each time you pair or remove a device, so it is always complete.

To copy the key, in case you ever start over without a backup of Home Assistant, click the pencil on the bridge's card, and then **Show** next to **Backup key**.

### With your own YAML {#back-up-the-bridge-s-keys}

This backup is optional.

1. Make a key of 32 random bytes with `openssl rand -base64 32`, for example in Home Assistant's Terminal app. The bridge refuses a password.
2. Add it to ESPHome's **Secrets** as `backup_key: "the key"`, and keep a copy outside Home Assistant.
3. At the end of the bridge's config, remove the `#` in front of `backup_key: !secret backup_key`. Keep the two spaces before it.
4. Install the bridge again.

**Backup** on the bridge's page now shows how many devices are saved, or `None yet` before you pair one. The backup is encrypted and stored on your MQTT broker.

## Replace a broken bridge

A new board can take over with all devices, if the bridge made a [backup](#backup-of-the-bridge). Turn off the old board first, and don't use it as a bridge again.

### A bridge from the browser

1. On the **ESP-NOW** page, press **Replace** on the card of the old bridge. It shows these steps too, and what is next.
2. [Install the bridge](flash.md) on another board, and add it when Home Assistant finds it.
3. Wait about a minute. Home Assistant gives the new bridge the backup key, and the bridge restores its devices.

The card then lists the devices that haven't reported yet, and says when all are back. A device that sleeps comes back when it next wakes.

If the old bridge is still listed as offline next to the new one, its card offers to give its devices to the new one. Press **Replace** there. This happens if you have several bridges, or if the old one was still on when the new one came. It needs a new bridge that you haven't paired anything with, so the page asks before the first pairing. If you already paired one, remove that device on the page. The new bridge can then get the others, and you pair the removed one again.

If you started over with a new Home Assistant, the page says that the bridge can't open the backup. Click **Enter the key** there and use your copy of the key before you pair any device.

### A bridge from your own YAML {#replace-yaml}

Flash another board with the same config and the same secrets, with the [backup key](#back-up-the-bridge-s-keys) in them. Change `variant` if the chip is different. If the bridge has a `name`, keep it.

### If the devices don't come back

- The devices find the new bridge without pairing. You can send a command to a device once it has reported.
- **Backup** says `Not readable, made with another backup key` if the new board has a different key. Give it the old one. If you already paired a device on it, it no longer restores. The old backup is then kept in the retained MQTT message `espnow2mqtt/<name>/backup_old`. The name is `bridge`, unless you have several bridges.
- To start without the old devices but with the same key, first delete the retained MQTT message `espnow2mqtt/<name>/backup`.
- Without a backup, [pair every device again](pairing.md#pair-a-device-again).

## Move Home Assistant to another computer {#move-home-assistant}

1. Restore your backup of Home Assistant on the new computer. It has the integration and the bridge's backup key in it. Include the apps too, if your MQTT broker is one of them.
2. Open the **ESP-NOW** page. If the bridge's card says that it can't connect to MQTT, press **Connect** there. The bridge then gets the new address. In your own YAML, change the address and install the bridge again.
3. Plug a bridge on a USB cable into the new computer.

You don't have to pair the devices again. If your MQTT broker starts empty, each device shows its state after its next report.

## LED of the bridge

Many boards have a small LED built in, and Home Assistant can switch it. You don't connect anything. The bridge only needs the number of the pin that the LED is wired to, and each board uses another one:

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

### A bridge from the browser {#led-browser}

The bridge has to be [added to Home Assistant](flash.md#_3-add-it-to-home-assistant) with the integration. [Update](#updates) both if they are older than 0.8.2.

1. On the **ESP-NOW** page, click the pencil on the bridge's card, and then **Set up** next to **Built-in LED**.
2. Enter the number from the table. For a color LED, select **It is a color LED**, which needs a bridge that is newer than 0.11.0.
3. Click **Blink and save**. The LED blinks three times.
4. The page asks if the LED is off now. If it is on, click **No, it's on**, and the bridge turns the switch around.

The bridge refuses pins that its flash memory, USB, serial port or BOOT button need. It can't know what else is on your board, so use only the number of the LED. If a pin makes the bridge restart, it forgets that pin and starts as before.

### A bridge from your own YAML {#led-yaml}

Add `led_pin` under `espnow2mqtt`. For an ESP32-C3 SuperMini:

```yaml
espnow2mqtt:
  led_pin:
    number: GPIO8
    inverted: true
    ignore_strapping_warning: true
```

`inverted: true` is for an LED that lights up when its pin is low. `ignore_strapping_warning: true` hides a warning from ESPHome about pins that the chip reads when it starts, such as GPIO8 on an ESP32-C3. The LED that is already on the board is fine there.

For a color LED, use this line instead, with the number of your board:

```yaml
espnow2mqtt:
  color_led_pin: GPIO48
```

### The switch

The bridge's page in Home Assistant then has a switch named **LED**. It is off at first, and keeps its state after a restart. If it does the opposite of what it says, enter the pin again and answer the question about the LED, or change `inverted` in the YAML. To remove it, click **Remove** where you entered the pin, or take the lines out of the YAML.

### What it shows by itself

Once the bridge knows the LED, it also tells you what is wrong when Home Assistant can't:

| The LED | Meaning |
|---|---|
| Blinks fast | No Wi-Fi. Check the router, or [connect the bridge again](flash.md#_2-connect-it-to-wi-fi). For a bridge on a USB cable: Home Assistant doesn't have its port open |
| Flashes twice, then pauses | Wi-Fi or the cable works, but MQTT doesn't. Check that your MQTT broker runs |
| Blinks slowly | A new device can pair now |

It waits 15 seconds before it shows a missing connection. Otherwise it does what the switch says.

## Chip temperature

The bridge measures how warm its chip is, which helps if it sits in a closed case. The sensor is disabled at first. To see it, open the bridge's page in Home Assistant and click **+1 disabled entity** under **Diagnostic**. Click **Chip temperature**, open its settings and turn on **Enabled**. Home Assistant adds it half a minute later, and it gets a new value every minute.

The chip is always warmer than the air around it, and the value can be off by a few degrees. A bridge with the first ESP32 doesn't have the sensor, because that chip can't measure its temperature reliably. If your own YAML already has ESPHome's `internal_temperature`, the bridge leaves the measuring to that.

## Change from your own YAML {#from-yaml}

You can install this firmware on a board that runs a bridge from your own YAML. Choose to erase the board, go through [the steps](flash.md) and pair your devices again. The integration replaces the old encryption key in ESPHome's entry. Without the integration, first delete the bridge from **ESPHome** in **Settings > Devices & services**.

To go back, install your YAML over USB. Home Assistant then asks for the key from your secrets.
