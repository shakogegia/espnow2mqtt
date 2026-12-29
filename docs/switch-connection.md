# Switch between Wi-Fi and USB

A bridge can change from Wi-Fi to a USB cable, or back, from Home Assistant. You don't need a browser that can install firmware, and you don't pair your devices again.

This is for a bridge that you [installed from the browser](bridges.md#install). For your own YAML, see [below](#own-yaml).

## What stays and what changes {#what-changes}

- **It keeps** its paired devices, its name, its backup, and its LED and antenna settings.
- **Its Wi-Fi channel can change**, and then your devices have to search for it. On Wi-Fi, the bridge uses your router's channel. On a cable, it stays on the channel that it had last.
- **It is offline** for a few minutes while it changes.
- **If it doesn't work**, for example because of a wrong password or a cable that only has power, the bridge goes back to the connection it had. That takes 5 minutes.

[Update the bridge](bridge.md#updates) and the integration first. Both need version 0.15.0 or later.

## From USB to Wi-Fi {#usb-to-wifi}

1. Leave the bridge plugged into the computer that runs Home Assistant.
2. On the **ESP-NOW** page, select **[Settings](bridge.md#settings)** on the bridge's card.
3. Next to **Wi-Fi**, click **Use it**. Type the name and the password of your 2.4 GHz network. If this is your first bridge on Wi-Fi, also enter [the MQTT login of the bridge](integration.md#mqtt-login). Then click **Use Wi-Fi**.
4. When the page says that the bridge uses Wi-Fi, unplug it and put it where you want it.

Home Assistant sends the other firmware and the password over the cable. Then it connects the bridge to MQTT and adds it to ESPHome, which brings the bridge its updates. Only the bridge keeps the password of the Wi-Fi.

Home Assistant has to find the bridge in your network, so both have to be in the same one.

## From Wi-Fi to USB {#wifi-to-usb}

1. Plug the bridge into the computer that runs Home Assistant. In Docker, [give it the port](usb.md#docker).
2. Under **Settings > Devices & services**, open **ESP-NOW** and select **Add a USB bridge**. Select its port.
3. Home Assistant finds the bridge there and asks if it should use the cable. Select **Submit** and wait a minute or two.

The bridge downloads the other firmware by itself, and stays on your router's Wi-Fi channel, so your devices don't have to search for it.

ESPHome no longer reaches the bridge after that, and still lists it. When the bridge is online on the cable, a message under **Settings > Repairs** asks you to delete it there. Its button **Learn more** opens ESPHome, which is also under **Settings > Devices & services**. Delete the bridge there, and the message goes away.

## If devices don't come back {#devices}

Wait a few minutes first. A device that is always on finds the bridge within about two minutes, and one that sleeps when it next wakes.

- **On a USB cable:** [try another channel](troubleshooting.md#usb-channel).
- **On Wi-Fi:** the bridge is probably in another place now. Check [its range](range.md), and set a fixed 2.4 GHz channel in your router so that your devices rarely have to search.
- **The bridge itself is offline:** wait 5 minutes until it is back on its old connection, and try again.

You don't have to forget or pair a device for this.

## With your own YAML {#own-yaml}

Change the bridge's connection in its YAML, as on the page for [Wi-Fi](install.md), for [USB](usb-esphome.md) or for [a network cable](ethernet.md), and install it over the cable without erasing the board. Then delete the old entry: a bridge that was on Wi-Fi under **Settings > Devices & services > ESPHome**, and one that was on a cable under **ESP-NOW** there.

If you put the firmware for the cable on a bridge that was on Wi-Fi, from the browser or with your own YAML, a message under **Settings > Repairs** reminds you to delete the old entry from ESPHome.

If you want to use another board instead, [replace the bridge](backup.md#replace-a-broken-bridge). A bridge on a cable can take over from one on Wi-Fi, and the other way around.
