# Back up and replace the bridge

The bridge saves its paired devices by itself. If the board breaks, or Home Assistant moves to another computer, your devices keep working and you don't pair them again.

## Backup of the bridge

The bridge keeps an encrypted backup of its devices on your MQTT broker. A new board can [take over](#replace-a-broken-bridge) with it.

With the ESP-NOW integration, there is nothing to set up. Home Assistant makes the key and keeps it in its own backups. The **ESP-NOW** page shows how many devices are saved, and says so if something is wrong with the backup. The bridge renews the backup each time you pair or remove a device, so it is always complete.

To copy the key, in case you ever start over without a backup of Home Assistant, select **[Settings](bridge.md#settings)** on the bridge's card, and then **Show** next to **Backup key**.

### If you built it in ESPHome {#back-up-the-bridge-s-keys}

Home Assistant does the same for this bridge if two things are true:

- The bridge is added under **ESPHome** in **Settings > Devices & services**, and not only under **ESP-NOW**.
- Its config has the actions `seal_key` and `set_backup_key_sealed`. Home Assistant sends the key with them in a form that only the bridge can read. A config that you copied before version 0.48.0 doesn't have them. Copy the lines under `actions:` from [`bridge.yaml`](https://github.com/shakogegia/espnow2mqtt/blob/stable/firmware/bridge.yaml), add `id: bridge` under `espnow2mqtt:`, and install the bridge again.

Without the integration, or to keep the key in your YAML, use a key of your own:

1. Make a key of 32 random bytes with `openssl rand -base64 32`, for example in Home Assistant's Terminal app. The bridge refuses a password.
2. Add it to ESPHome's **Secrets** as `backup_key: "the key"`, and keep a copy outside Home Assistant.
3. At the end of the bridge's config, remove the `#` in front of `backup_key`. Keep the two spaces before it:

   ```diff
   -  # backup_key: !secret backup_key
   +  backup_key: !secret backup_key
   ```

4. Install the bridge again.

**Backup** on the bridge's page now shows how many devices are saved, or `None yet` before you pair one.

## Replace the bridge {#replace-a-broken-bridge}

A new board can take over with all devices, if the bridge made a [backup](#backup-of-the-bridge). That works for a bridge that broke, and for one that still works, such as to use a better board. Unplug the old board first, and don't use it as a bridge again.

### A bridge from the browser

1. On the **ESP-NOW** page, select **[Settings](bridge.md#settings)** on the card of the old bridge, and then **Replace** next to **Another board** (from version 0.35.0). If the bridge has been offline for a minute, its card also has the button **Replace**. Both show these steps too, and what is next.
2. Unplug the old bridge.
3. [Install the bridge](flash.md) on another board, and add it when Home Assistant finds it. If it is on a USB cable, plug it in and select its port. If the port has the same name as before, such as in Docker, Home Assistant finds it without that.
4. Wait about a minute. Home Assistant gives the new bridge the backup key, and the bridge restores its devices.

The card then lists the devices that haven't reported yet, and says when all are back. A device that sleeps comes back when it next wakes.

If the old bridge is still listed as offline next to the new one, its card offers to give its devices to the new one. Press **Replace** there. This happens if you have several bridges, or if the old one was still on when the new one came. It needs a new bridge that you haven't paired anything with, so the page asks before the first pairing. If you already paired one, remove that device on the page. The new bridge can then get the others, and you pair the removed one again.

If you started over with a new Home Assistant, the page says that the bridge can't open the backup. Click **Enter the key** there and use your copy of the key before you pair any device.

### A bridge built in ESPHome {#replace-yaml}

Unplug the old bridge. Flash another board with the same config and the same secrets. Change `variant` if the chip is different. If the bridge has a `name`, keep it. If Home Assistant keeps the [backup key](#back-up-the-bridge-s-keys), add the new board under **ESPHome** when it is discovered, and wait about a minute.

The new board can also have another config, such as the one for [a network cable](ethernet.md), or [the firmware from the browser](#a-bridge-from-the-browser).

### If the devices don't come back

- The devices find the new bridge without pairing. You can send a command to a device once it has reported.
- **Backup** says `Not readable, made with another backup key` if the new board has a different key. Give it the old one. If you already paired a device on it, it no longer restores. The old backup is then kept in the retained MQTT message `espnow2mqtt/<name>/backup_old`. The name is `bridge`, unless you have several bridges.
- To start without the old devices but with the same key, first delete the retained MQTT message `espnow2mqtt/<name>/backup`.
- A bridge before version 0.40.0 doesn't restore a backup with more than 32 devices. **Backup** then says `Failed, TooManyDevices`. Update that bridge.
- Without a backup, [pair every device again](pairing.md#pair-a-device-again).

## Move Home Assistant to another computer {#move-home-assistant}

1. Restore your backup of Home Assistant on the new computer. It has the integration and the bridge's backup key in it. Include the apps too, if your MQTT broker is one of them.
2. Open the **ESP-NOW** page. If the bridge's card says that it can't connect to MQTT, press **Connect** there. The bridge then gets [its MQTT login](integration.md#mqtt-login) again. If you entered an address for the broker there and it has changed, [change it first](troubleshooting.md#mqtt-login). If you built the bridge in ESPHome, change the address in its secrets and install it again.
3. Plug a bridge on a USB cable into the new computer.

You don't have to pair the devices again. If your MQTT broker starts empty, each device shows its state after its next report.
