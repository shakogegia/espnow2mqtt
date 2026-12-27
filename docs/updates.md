# Update a device over ESP-NOW (OTA)

You can always install new firmware on a device over USB. With OTA updates, you need no cable, and the device needs no Wi-Fi either: the new firmware comes over ESP-NOW, through the bridge.

There are two ways to [install new firmware](#install-new-firmware), both on the **ESP-NOW** page in Home Assistant:

- **[Upload a file](#file)** that you built, with ESPHome or Arduino.
- **[Install from ESPHome](#build)**, which is easier if you use ESPHome. One button builds the firmware and installs it.

Either way, Home Assistant signs the firmware with your key, and a device takes only what that key signed.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/sketches/update-dark.svg">
  <img width="560" src="./images/sketches/update-light.svg" alt="ESPHome builds a file. The ESP-NOW page in Home Assistant signs it, and the bridge sends it to the device over ESP-NOW.">
</picture>

A device takes updates only after you turn this on for it. For that, one last firmware goes over USB.

::: warning An ESP8266 can't go back to its old firmware
An ESP32 starts its old firmware again if the new one doesn't work. An ESP8266 can't, so a bad update leaves it dead until you connect it to a computer over USB. [Read this first](#esp8266) if you have one.
:::

## Set it up once

1. In Home Assistant, open the **ESP-NOW** page and select a device. Under **Updates without a cable**, select **Set up**.
2. Select **Make a key**. Home Assistant keeps this key and signs with it. If you don't want that, [keep the key on your computer](#command-line).
3. Select **Copy lines**, and add them to the device's YAML. For a sketch, see [Arduino](#arduino).

   ```diff
    espnow2mqtt_device:
   +  updates:
   +    public_key: "BNX6tjpP…"
   ```

4. Install it over USB, for the last time.

On an ESP8266, the lines also have [`accept_risk: true`](#esp8266). After the install over USB, press **RST** on the board once, or unplug it and plug it in again. Until then, it takes no updates.

All your devices can have the same key. For the next one, only steps 3 and 4 are left. A new device can [get the key with its first firmware](esphome.md#_2-install-it), so it needs the cable only once.

The public key isn't secret. The private one is in Home Assistant's backups. Without it, you can only update over USB, so select **Save key** if you have no backups.

## Install new firmware

You need [the setup](#set-it-up-once) for both ways. Leave the `name` and the `public_key` in the device's YAML as they are, or the device refuses the firmware.

| | [Upload a file](#file) | [Install from ESPHome](#build) |
|---|---|---|
| Works with | ESPHome and Arduino | ESPHome |
| What you do | Build the firmware, download it and drop it on the page | Select one button |

### Upload a file {#file}

1. Build the firmware and get its file:
   - **ESPHome:** select **Install** and **Download firmware binary**, and take the **OTA format**. The factory format doesn't work here. For an ESP8266, take the **Standard format**.
   - **Arduino:** see [where the file is](#arduino).
2. On the **ESP-NOW** page, open the device and drop the file on **Install new firmware**.

### Install from ESPHome {#build}

1. Change the device's YAML in ESPHome and save it. The device's page has a link to it under **Install new firmware**, from version 0.22.0 of the integration.
2. On the **ESP-NOW** page, open the device and select **Install from ESPHome**.

ESPHome builds the firmware, and the bridge sends it. The first build of a device takes several minutes. It goes on if you close the page. If the build fails, the page says so, and ESPHome shows why when you open the device there.

If the YAML has changes that the device doesn't have yet, the list of devices says **Update available**, and the page of the device says **Changed in ESPHome**. As in ESPHome, every saved edit counts, even a comment. Select **Update them** below the list to update all of these devices, one after the other. That button needs version 0.20.0 of the integration.

Versions 0.16 and 0.17 of the integration call the button **Build and install**, and older ones don't have it. If ESPHome is an app in Home Assistant, it is there without a setup.

#### ESPHome in its own container or on another computer {#esphome-address}

Tell Home Assistant once where your ESPHome is:

1. Open **Settings > Devices & services > ESP-NOW** and select the gear.
2. Under **Address of ESPHome**, enter the address where you open it in your browser, such as `http://192.0.2.10:6052`. An address with `localhost` works only if both run on the same computer and the container of Home Assistant uses the network of its host.
3. If ESPHome asks for a user name and a password, enter them, too. Home Assistant keeps them in its settings, so they are also in its backups.

Home Assistant checks that ESPHome answers, and the page then has the button. This needs version 0.17.0 of the integration and a current version of ESPHome, which has to run while you build.

### What happens then

Home Assistant checks that the firmware has your key and fits this device, signs it, and tells the bridge to send it. If something doesn't fit, the page says what.

A device on mains power starts at once. A device on a battery starts when it next wakes, and stays awake until it is done. The bridge updates one device at a time, and the others wait. How long a download takes depends on the signal. On an ESP32-C3 with a fair signal of -71 dBm, it took about two minutes with version 0.12. Newer versions are faster, once both the bridge and the firmware that runs on the device have them. The recent activity on the page says how long each one took. It also says how much of that went into the device's flash and how often packets got lost, if the device had version 0.22 or later before the update.

### Several identical devices {#identical}

Say you have five identical window sensors, all with the same firmware. You install the new firmware on one of them and see that it works. The page then offers to install it on the other four, too. For this, the five need the same [`product`](#more-settings).

## Get a new version of espnow2mqtt {#new-version}

The page says when a newer version of espnow2mqtt has something new for a device, such as **3 devices can get espnow2mqtt 0.14.0** below the list. Many versions change only the bridge or the page, and then your devices need nothing. An older device [goes on working with a newer bridge](bridge.md#devices-keep-working), so you need it only if the [changelog](changelog.md) has something that you want.

- **ESPHome:** the examples take the code of the latest release, which is what `@stable` means. Select **Update them** below the list, and ESPHome builds the firmware of one device after the other. For a single device, open it and select **Update**. A device without [this setup](#set-it-up-once) needs USB. If your YAML has a version such as `@v0.12.0` instead of `@stable`, change it first. The page tells you if that is why a device can't get a newer version. A YAML with `@main` [works too](esphome.md#source).
- **PlatformIO:** set `lib_deps` to the version [in this guide](arduino.md#get-the-library), and build again.
- **Arduino IDE:** add the ZIP file of [the latest release](https://github.com/shakogegia/espnow2mqtt/releases/latest) as [the first time](arduino.md#get-the-library), and build again.
- **The ready-made [sensor](sensor.md#update) or [test device](test-device.md):** connect the board over USB and install it from your browser again. Don't choose to erase the board, and it stays paired.

## More settings

The public key is enough. These lines are optional, and help if several devices take the same firmware or you want to number your versions:

```diff
 espnow2mqtt_device:
   updates:
     public_key: "BNX6tjpP…"
+    product: garden_sensor
+    version: "1.0.0"
+    build: 1
```

- `product` says which devices take the same firmware. A device takes only firmware of its own product. Without it, it is the name of the device in ESPHome, so each device has its own. Set it if the same firmware runs on several devices, which must have the same chip. Set it to the old name, too, before you rename a device in ESPHome.
- `version` is a text for you. Home Assistant shows it.
- `build` must be higher for each new firmware. Without it, it is the time of the build, so you don't have to think about it. A device that has once got a time takes no small numbers any more, except over USB.

### Arduino {#arduino}

Give the device a product, a version, your public key and a build:

```diff cpp
+static const e2m::Updates updates = {"e2m-firmware-1", "garden_sensor", "1.0.0", "BNX6tjpP…", 1};
+
 e2m::Esp32Device device({
     .name = "Garden",
+    .updates = &updates,
 });
```

The first text always stays the same. It is how Home Assistant finds the rest in the firmware. Raise the build, the last number, for each new firmware. PlatformIO writes the file to `.pio/build/<board>/firmware.bin`, and you can drop it on the page, too.

## On an ESP8266 {#esp8266}

::: danger A failed update can leave the device dead
**It stays dead until you connect it to a computer over USB,** and nothing in Home Assistant can bring it back. This happens if:

- **the new firmware doesn't work,** so it crashes or can't reach the bridge
- **the power fails while the device installs it.** That takes some seconds at the end, after the download
:::

An ESP32 keeps its old firmware next to the new one and starts it again if something goes wrong. An ESP8266 has only one place for a firmware, so it copies the new one over the old one. So don't use this for a device that you can't reach, such as one on a roof or inside a wall.

These updates are off, as on an ESP32. To turn them on, [set them up](#set-it-up-once) in the same way, with one more line that says that you know the risk:

<!-- tabs -->

```diff [ESPHome]
 espnow2mqtt_device:
   updates:
     public_key: "BNX6tjpP…"
+    accept_risk: true
```

```diff cpp [Arduino]
 e2m::Esp8266Device device({
     .name = "Mailbox",
     .updates = &updates,
+    .accept_update_risk = true,
 });
```

<!-- /tabs -->

Without it, ESPHome refuses the config, and in Arduino, `begin()` returns `false`.

The device and the integration need version 0.18.0 or later. The **ESP-NOW** page then warns you each time before it installs a firmware on an ESP8266. An older bridge can send the firmware too, but Home Assistant's own update dialog shows the warning only if the bridge has 0.18.0 as well.

**To keep the risk low:**

- Try each new firmware first on a board that you can reach. If it works there, install it on the others.
- Install small changes, and don't touch the pairing code, the pins or the sleep times without a cable at hand.
- Don't take the power off until the device reports again. On a battery, charge or change it first.
- After each install over USB, press **RST** on the board once, or unplug it and plug it in again. Until then, it refuses updates, because its next restart would not start the new firmware.

**What the device checks.** It copies the new firmware only when all of it has arrived, your signature fits, and nothing in it is damaged. A lost connection or an empty battery during the download changes nothing. But no check can tell if the firmware works.

**If the device is dead,** connect it over USB and install a firmware that works, as [the first time](esphome.md). It stays paired if you don't erase the board.

**It needs free space.** The old and the new firmware must fit into the flash together. With 4 MB, as on a NodeMCU or a D1 mini, they always do. With 1 MB, as on many ESP-01 boards, each can have about 450 KB. If there is no room, the device says so and keeps its old firmware.

This is new. It has worked several times on one real ESP8266 so far, and nobody has tried yet what happens if the power fails. **Did it work on your board, or not? [Tell us](https://github.com/shakogegia/espnow2mqtt/issues/new?template=board.yml).**

## Keep the key on your computer {#command-line}

Then Home Assistant can't sign, and nobody who controls it can put their own firmware on a device. You need the [repo](https://github.com/shakogegia/espnow2mqtt) and [uv](https://docs.astral.sh/uv/), which gets the Python packages of the tool.

1. Make your key:

   ```sh
   uv run tools/ota.py key
   ```

   It writes `firmware-key.pem` and prints the public key for the YAML. **Keep a copy of the file in a safe place.** Without it you can only update over USB, and whoever has it can put any firmware on your devices.

2. Add the public key to the device as above, and flash it over USB.
3. Send each new firmware to your MQTT broker:

   ```sh
   uv run tools/ota.py publish firmware.ota.bin --host 192.0.2.10 --user mqtt_user
   ```

4. Open the device on the **ESP-NOW** page and select **Install**.

`uv run tools/ota.py remove garden_sensor --host …` takes the firmware back from the broker.

If you want to install from the page later, select **Set up** and **I have a key**, and choose `firmware-key.pem`. The devices don't need USB again for that.

## If something goes wrong

- **A lost connection or an empty battery** changes nothing. The old firmware stays until the new one is complete and checked. The device tries up to three times.
- **A firmware that can't reach the bridge** is taken back on an ESP32. After its first start, it has 5 minutes to get an answer from the bridge. If it doesn't, or if it crashes or sleeps before that, the old firmware starts again. An ESP8266 [can't do that](#esp8266).
- **A firmware that reaches the bridge but does something else wrong** stays. Install a fixed one with a higher build. A device never goes back to a lower build over the air.

The reason of a failure is in the update's details in Home Assistant, and in the bridge's log.

## What to know about security

- **If Home Assistant has the key, whoever controls it can install any firmware on your devices.** This also goes for somebody with one of its backups, and for other integrations and apps that can read its files. Only administrators can use the key on the page. Somebody who has only the MQTT password or the bridge still can't sign.
- If somebody else got the key, make or choose a new one, and install firmware with it over USB. A device keeps the key that is in its firmware.
- If you delete the **ESP-NOW** integration from Home Assistant, the key is gone, too. Save it before.
- **Everybody who can read your MQTT broker can read the firmware.** Don't put passwords into it. The pairing code of a device is in there too, and the code of an alarm if you wrote it into the YAML. So give the MQTT users only the topics that they need.
- Somebody who can write to the MQTT broker can delete a firmware, or offer an older one that you signed. A device takes that one only if it is newer than its own.
- The signature protects updates over the air. Somebody who holds the device can still flash it over USB.

## What it needs

An ESP8266 needs only [free space](#esp8266) and the broker. An ESP32 needs all of this:

- **Two app partitions.** ESPHome and Arduino have them by default on boards with 4 MB of flash or more. In Arduino, don't pick a partition table without OTA, such as "Huge APP".
- **The rollback of the ESP-IDF bootloader.** ESPHome turns it on by itself when you add `updates`. Arduino has it on. In your own ESP-IDF project, set `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`. A device that was flashed over USB before you added `updates` needs USB once more, because the bootloader doesn't change over the air.
- **An MQTT broker that keeps messages of 2000 bytes,** one for each 2000 bytes of firmware. Mosquitto does.
