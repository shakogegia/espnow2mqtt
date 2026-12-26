# Look after the bridge

The bridge needs little care. If something is wrong, its card on the **ESP-NOW** page says so.

| You want to | |
|---|---|
| Install a new version | [Updates](#updates) |
| Enter a new Wi-Fi password | [Change the Wi-Fi](#change-the-wi-fi) |
| Use a USB cable instead of Wi-Fi, or the other way around | [Change the connection](#change-the-connection) |
| Move a USB bridge to a quieter Wi-Fi channel | [Its Wi-Fi channel](#its-wi-fi-channel) |
| Use a new board, because the old one broke | [Replace a broken bridge](backup.md#replace-a-broken-bridge) |
| Move Home Assistant to another computer | [Move Home Assistant](backup.md#move-home-assistant) |
| Switch the small LED on the board, or see what its blinking means | [LED of the bridge](led.md) |
| Put it in a case | [Print a case](enclosure.md), and [measure how warm it gets](#chip-temperature) |

## Updates

When there is a new version, Home Assistant offers it on the **ESP-NOW** page and on the bridge's own page. The bridge downloads it from this website. It keeps its Wi-Fi, its login and its devices. [What's new](changelog.md) lists what changed.

The bridge looks for a new version when it starts and every 6 hours. To look now, press **Check for updates** on the bridge's page. If nothing shows up after a few seconds, there is no new version, or the bridge couldn't reach this website, which its log says.

A bridge with version 0.8.1 or older doesn't have that button. Open **Settings > System > Updates** in Home Assistant instead, and select **Check for updates** at the top.

**On a USB cable**, Home Assistant downloads the new version and sends it over the cable, which takes a few minutes. The bridge works during that time, and then restarts. To look for one now, run the action `homeassistant.update_entity` on its **Firmware** entity.

**Built in ESPHome**, the bridge is updated there: install it again. If it is on a USB cable, disable ESP-NOW under **Settings > Devices & services** while you do that, or plug the bridge into another computer. Otherwise both use the port.

::: warning Don't erase the board
You can also install a new version [from the browser](flash.md). If it asks, don't choose to erase the board. That deletes the paired devices, and only a [backup](backup.md#backup-of-the-bridge) brings them back.
:::

## Change the Wi-Fi

Connect the bridge to a computer over USB and use [Connect to Wi-Fi](https://shakogegia.github.io/espnow2mqtt/flash#_2-connect-it-to-wi-fi). It keeps its devices. For a bridge that you built in ESPHome, change ESPHome's secrets and install it again.

## Change the connection

A bridge can change from Wi-Fi to USB, or back. It keeps its paired devices, its name and its backup.

### From Wi-Fi to USB {#wifi-to-usb}

For a bridge that you installed from the browser. This needs version 0.15.0 or later of the integration and the bridge. With an older one, [install the firmware for USB](usb.md) from your browser instead, and don't choose to erase the board.

1. [Update the bridge](#updates).
2. Plug it into the computer that runs Home Assistant. In Docker, [give it the port](usb.md#docker).
3. Under **Settings > Devices & services**, open **ESP-NOW** and select **Add a USB bridge**. Select its port.
4. Home Assistant finds the bridge there and asks if it should use the cable. Select **Submit** and wait a minute or two.

The bridge downloads the other firmware by itself, and stays on your router's Wi-Fi channel, so your devices don't have to search for it. When it is online on the cable, Home Assistant removes it from ESPHome.

If something goes wrong, such as a cable that only has power, the bridge goes back to Wi-Fi after 5 minutes.

For a bridge with your own YAML, change its connection [in ESPHome](usb-esphome.md) and install it over the cable. Then delete the old one under **Settings > Devices & services > ESPHome**.

### From USB to Wi-Fi {#usb-to-wifi}

1. Delete the bridge under **Settings > Devices & services > ESP-NOW**.
2. [Install the firmware for Wi-Fi](flash.md) from your browser. **Don't choose to erase the board**, or you have to pair your devices again.

If you want to use another board, [replace the bridge](backup.md#replace-a-broken-bridge). A bridge on a cable can take over from one on Wi-Fi, and the other way around.

## Its Wi-Fi channel

A Wi-Fi channel is a number from 1 to 13. The bridge and its devices only hear each other on the same one. You choose it only for the bridge, because each device searches for the bridge and then stays on its channel.

- **A bridge on Wi-Fi** uses the channel of your router.
- **A bridge on a USB cable** has its own, from 1 to 11. It starts on channel 1, or on your router's channel if it was on Wi-Fi before. To change it, click the pencil on the bridge's card, and then **Change** next to **Wi-Fi channel**. Channels 1, 6 and 11 don't overlap, so take one of them that your router doesn't use.

After a change, a device that is always on finds the bridge within about two minutes, and one that sleeps when it next wakes. You don't pair them again.

If they don't come back within a few minutes, [try another channel](troubleshooting.md#usb-channel).

## Chip temperature

The bridge measures how warm its chip is, which helps if it sits in a closed case. The sensor is disabled at first. To see it, open the bridge's page in Home Assistant and click **+1 disabled entity** under **Diagnostic**. Click **Chip temperature**, open its settings and turn on **Enabled**. Home Assistant adds it half a minute later, and it gets a new value every minute.

The chip is always warmer than the air around it, and the value can be off by a few degrees. A bridge with the first ESP32 doesn't have the sensor, because that chip can't measure its temperature reliably. If your own YAML already has ESPHome's `internal_temperature`, the bridge leaves the measuring to that.

## Change from ESPHome to the ready firmware {#from-yaml}

You can also put the ready firmware on a board with a bridge that you built in ESPHome. Choose to erase the board, go through [the steps](flash.md) and pair your devices again. The integration replaces the old encryption key in ESPHome's entry. Without the integration, first delete the bridge from **ESPHome** in **Settings > Devices & services**.

To go back, install your own config over USB. Home Assistant then asks for the key from your secrets.

## What is in the firmware

The firmware that you install from the browser is built by GitHub from the [public source code](https://github.com/shakogegia/espnow2mqtt), for each release. It contains no accounts or passwords, and it only contacts your Wi-Fi, Home Assistant, your MQTT broker and this website.

It also contains ESPHome and Espressif's Wi-Fi libraries, and as a whole it is under the GPL-3.0. [The list of its parts](../firmware/SOURCES.md) says where the source code of each one is.
