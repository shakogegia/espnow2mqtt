# Look after the bridge

The bridge needs little care. If something is wrong, its card on the **ESP-NOW** page says so.

| You want to | |
|---|---|
| Install a new version | [Updates](#updates) |
| Enter a new Wi-Fi password | [Change the Wi-Fi](#change-the-wi-fi) |
| Use a USB cable instead of Wi-Fi, or the other way around | [Switch between Wi-Fi and USB](switch-connection.md) |
| Move a bridge on a cable to a quieter Wi-Fi channel | [Its Wi-Fi channel](#its-wi-fi-channel) |
| Use another board, because the old one broke or to get a better one | [Replace the bridge](backup.md#replace-a-broken-bridge) |
| Move Home Assistant to another computer | [Move Home Assistant](backup.md#move-home-assistant) |
| Switch the small LED on the board, or see what its blinking means | [LED of the bridge](led.md) |
| Put it in a case | [Print a case](enclosure.md), and [measure how warm it gets](#chip-temperature) |

## Updates

When there is a new version, Home Assistant offers it on the **ESP-NOW** page and on the bridge's own page. The bridge downloads it from this website. It keeps its Wi-Fi, its login and its devices. [What's new](changelog.md) lists what changed.

The bridge looks for a new version when it starts and every 6 hours. Home Assistant also looks when you open the **ESP-NOW** page, but not again within 10 minutes. So a new version shows up there soon after it is out. For that, Home Assistant and a bridge on Wi-Fi or a network cable have to reach the internet. Before version 0.42.0, the page looks only when you select **Check for updates** on the bridge's card.

**On a USB cable**, Home Assistant downloads the new version and sends it over the cable, which takes a few minutes. The bridge works during that time, and then restarts.

**A bridge that you installed from the browser takes only updates that this project signed**, over Wi-Fi, a network cable or USB. So somebody who breaks into this website can't put their own firmware on it. You don't have to do anything for that. [How it works](design.md#updates-of-the-bridge).

**Built in ESPHome**, the bridge is updated there: install it again. If it is on a USB cable, disable ESP-NOW under **Settings > Devices & services** while you do that, or plug the bridge into another computer. Otherwise both use the port.

### Your devices keep working {#devices-keep-working}

An update of the bridge or of the integration never makes you update your devices. A paired device with firmware from version 0.6.0 or later keeps working with every newer bridge, however old its firmware is. The only exception is a security fix that can't be made in another way. Then the changelog says so at the top, and the ESP-NOW page names the devices that need new firmware.

This is about devices that are paired. To pair a device with very old firmware again, it can need newer firmware first.

::: warning Don't erase the board
You can also install a new version [from the browser](flash.md). If it asks, don't choose to erase the board. That deletes the paired devices, and only a [backup](backup.md#backup-of-the-bridge) brings them back.
:::

## Change the Wi-Fi

Connect the bridge to a computer over USB and use [Connect to Wi-Fi](https://shakogegia.github.io/espnow2mqtt/flash#_2-connect-it-to-wi-fi). It keeps its devices. For a bridge that you built in ESPHome, change ESPHome's secrets and install it again.

## Its settings {#settings}

On the **ESP-NOW** page, the bridge's card has the button **Settings**. Before version 0.39.0, the same settings are behind the pencil on the card. You see only those that your bridge has:

- its [built-in LED](led.md) and its [antenna](boards.md#antenna-pin)
- its [Wi-Fi channel](#its-wi-fi-channel), if it is on a cable
- [Long Range mode](range.md#long-range-mode)
- the [connection](switch-connection.md), over Wi-Fi or a USB cable
- the [backup key](backup.md#backup-of-the-bridge), and how to [replace the bridge](backup.md#replace-a-broken-bridge)

The pencil changes its name and its area.

## Change the connection

A bridge can [switch between Wi-Fi and USB](switch-connection.md) from Home Assistant. It keeps its paired devices, its name and its backup.

## Its Wi-Fi channel

A Wi-Fi channel is a number from 1 to 13. Some countries [stop at 11](#channels-12-and-13). The bridge and its devices only hear each other on the same one. You choose it only for the bridge, because each device searches for the bridge and then stays on its channel.

- **A bridge on Wi-Fi** uses the channel of your router.
- **A bridge on a USB cable or a [network cable](ethernet.md)** has its own. A new one listens for the Wi-Fi networks around it when it starts, and takes the quietest of 1, 6 and 11, which don't overlap. If it was on Wi-Fi before, it stays on your router's channel. Once it has devices, only you change its channel.

To change it, select **Settings** on the bridge's card, and then **Change** next to **Wi-Fi channel**. The bridge listens for a few seconds, and the page suggests a channel and says why. Your devices keep working meanwhile.

The bridge hears only Wi-Fi. It can't hear Zigbee, a microwave, or a board that sends badly on one channel. So the page also looks at your devices: if they get through well, it suggests to stay, and if many of their packets get lost or they are all gone, it suggests another channel.

After a change, a device that is always on finds the bridge within about two minutes, and one that sleeps when it next wakes. You don't pair them again.

If they don't come back within a few minutes, [try another channel](troubleshooting.md#usb-channel).

### Channels 12 and 13

Most countries allow the channels 12 and 13, for example all of Europe. In the US and Canada, Wi-Fi normally stops at 11, because the frequencies right above 13 are protected and the limits there are very strict.

So a bridge on a cable never takes 12 or 13 by itself, and the page never suggests them. You can choose them yourself if Home Assistant knows that you are in a country that allows them. Your country is under **Settings > System > General**. The list on the page stops at 11 if:

- no country is set there,
- Wi-Fi normally stops at 11 in your country, or
- the bridge has firmware from before version 0.49.0. Install its update first.

Which channels are allowed is up to the rules where you are, so set the country where the bridge really is.

Try 1, 6 and 11 first. 12 and 13 help only if those are busy and your devices lose packets. 12 overlaps with networks on 11, and so does 13 a little. A device that searches for the bridge also tries them last. We haven't tested them on real boards yet, so [tell us](https://github.com/shakogegia/espnow2mqtt/issues/new/choose) how it goes.

A bridge on Wi-Fi goes where your router is, also to 12 or 13. If you change it to a cable later, it stays there.

## Chip temperature

The bridge measures how warm its chip is, which helps if it sits in a closed case. The sensor is disabled at first. To see it, open the bridge's page in Home Assistant and click **+1 disabled entity** under **Diagnostic**. Click **Chip temperature**, open its settings and turn on **Enabled**. Home Assistant adds it half a minute later, and it gets a new value every minute.

The chip is always warmer than the air around it, and the value can be off by a few degrees. A bridge with the first ESP32 doesn't have the sensor, because that chip can't measure its temperature reliably. If your own YAML already has ESPHome's `internal_temperature`, the bridge leaves the measuring to that.

## Change from ESPHome to the ready firmware {#from-yaml}

You can also put the ready firmware on a board with a bridge that you built in ESPHome. First delete the bridge from **ESPHome** in **Settings > Devices & services**, because that still has the encryption key from your config. Then choose to erase the board, go through [the steps](flash.md) and pair your devices again.

To go back, install your own config over USB. Home Assistant then asks for the key from your secrets.

## What is in the firmware

The firmware that you install from the browser is built by GitHub from the [public source code](https://github.com/shakogegia/espnow2mqtt), for each release. It contains no accounts or passwords, and it only contacts your Wi-Fi, Home Assistant, your MQTT broker and this website.

It also contains ESPHome and Espressif's Wi-Fi libraries, and as a whole it is under the GPL-3.0. [The list of its parts](../firmware/SOURCES.md) says where the source code of each one is.
