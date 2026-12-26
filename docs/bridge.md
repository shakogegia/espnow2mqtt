# Look after the bridge

The bridge needs little care. If something is wrong, its card on the **ESP-NOW** page says so.

| You want to | |
|---|---|
| Install a new version | [Updates](#updates) |
| Enter a new Wi-Fi password | [Change the Wi-Fi](#change-the-wi-fi) |
| Use a new board, because the old one broke | [Replace a broken bridge](backup.md#replace-a-broken-bridge) |
| Move Home Assistant to another computer | [Move Home Assistant](backup.md#move-home-assistant) |
| Switch the small LED on the board, or see what its blinking means | [LED of the bridge](led.md) |
| Put it in a case | [Print a case](enclosure.md), and [measure how warm it gets](#chip-temperature) |

## Updates

When there is a new version, Home Assistant offers it on the **ESP-NOW** page and on the bridge's own page. The bridge downloads it from this website. It keeps its Wi-Fi, its login and its devices. [What's new](changelog.md) lists what changed.

The bridge looks for a new version when it starts and every 6 hours. To look now, press **Check for updates** on the bridge's page. If nothing shows up after a few seconds, there is no new version, or the bridge couldn't reach this website, which its log says.

A bridge with version 0.8.1 or older doesn't have that button. Open **Settings > System > Updates** in Home Assistant instead, and select **Check for updates** at the top.

A [bridge on a USB cable](usb.md#updates) gets its updates from Home Assistant, over the cable. To look for one now, run the action `homeassistant.update_entity` on its **Firmware** entity.

To update a bridge from your own YAML, install it again in ESPHome.

::: warning Don't erase the board
You can also install a new version [from the browser](flash.md). If it asks, don't choose to erase the board. That deletes the paired devices, and only a [backup](backup.md#backup-of-the-bridge) brings them back.
:::

## Change the Wi-Fi

Connect the bridge to a computer over USB and use [Connect to Wi-Fi](https://shakogegia.github.io/espnow2mqtt/flash#_2-connect-it-to-wi-fi). It keeps its devices. For a bridge from your own YAML, change ESPHome's secrets and install it again.

## Chip temperature

The bridge measures how warm its chip is, which helps if it sits in a closed case. The sensor is disabled at first. To see it, open the bridge's page in Home Assistant and click **+1 disabled entity** under **Diagnostic**. Click **Chip temperature**, open its settings and turn on **Enabled**. Home Assistant adds it half a minute later, and it gets a new value every minute.

The chip is always warmer than the air around it, and the value can be off by a few degrees. A bridge with the first ESP32 doesn't have the sensor, because that chip can't measure its temperature reliably. If your own YAML already has ESPHome's `internal_temperature`, the bridge leaves the measuring to that.

## Change from your own YAML {#from-yaml}

You can install this firmware on a board that runs a bridge from your own YAML. Choose to erase the board, go through [the steps](flash.md) and pair your devices again. The integration replaces the old encryption key in ESPHome's entry. Without the integration, first delete the bridge from **ESPHome** in **Settings > Devices & services**.

To go back, install your YAML over USB. Home Assistant then asks for the key from your secrets.
