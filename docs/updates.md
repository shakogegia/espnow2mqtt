# Update a device

You can always install new firmware on a device over USB. This page is about updates without a cable.

A device can get new firmware over ESP-NOW, through the bridge. You sign each firmware with your own key, and a device takes only what that key signed. Then it appears in Home Assistant as an update of the device.

It needs a device with this feature on it, so the first firmware goes over USB. The bridge needs nothing extra. An ESP8266 can't take updates this way.

## Set it up once

You need the [repo](https://github.com/shakogegia/espnow2mqtt) and [uv](https://docs.astral.sh/uv/), which gets the Python packages of the tool.

1. Make your key:

   ```sh
   uv run tools/ota.py key
   ```

   It writes `firmware-key.pem` and prints the public key. **Keep a copy of the file in a safe place.** Without it you can only update over USB, and whoever has it can put any firmware on your devices.

2. Add the public key to the device.

   In ESPHome:

   ```yaml
   espnow2mqtt_device:
     updates:
       product: garden_sensor   # the same for all devices that take this firmware
       build: 1                 # raise it for each new firmware
       version: "1.0.0"         # optional, for you
       public_key: "BNX6tjpP…"
   ```

   In Arduino:

   ```cpp
   static const e2m::Updates updates = {"e2m-firmware-1", "garden_sensor", "1.0.0", "BNX6tjpP…", 1};

   e2m::Esp32Device device({.name = "Garden", .updates = &updates});
   ```

   The first text always stays the same. It is how the tool finds the rest in the firmware.

3. Flash the device over USB.

Give each kind of device its own product. Two devices can share one only if the same firmware works on both, so they need the same chip.

## Publish a new firmware

1. Raise `build` and compile, but don't flash.
2. Send the app to your MQTT server:

   ```sh
   uv run tools/ota.py publish firmware.bin --host 192.0.2.10 --user mqtt_user
   ```

   ESPHome calls the file `firmware.bin` or `firmware.ota.bin`, and the ESPHome dashboard offers it as the **OTA format**. PlatformIO puts it in `.pio/build/<board>/firmware.bin`. The factory format doesn't work here.

3. In Home Assistant, open the device and install the update under **Firmware**.

A device on mains power starts at once. A device on a battery starts when it next wakes, and stays awake until it is done. The bridge updates one device at a time, and the others wait. If several devices have an update, the **ESP-NOW** page can install all of them. How long a download takes depends on the signal.

`uv run tools/ota.py remove garden_sensor --host …` takes the firmware back from the server.

## If something goes wrong

- **A lost connection or an empty battery** changes nothing. The old firmware stays until the new one is complete and checked. The device tries up to three times.
- **A firmware that can't reach the bridge** is taken back. After its first start, it has 5 minutes to get an answer from the bridge. If it doesn't, or if it crashes or sleeps before that, the old firmware starts again.
- **A firmware that reaches the bridge but does something else wrong** stays. Publish a fixed one with a higher build. A device never goes back to a lower build over the air.

The reason of a failure is in the update's details in Home Assistant, and in the bridge's log.

## What to know about security

- **Everybody who can read your MQTT server can read the firmware.** Don't put passwords into it. If your devices use a pairing code, it is in there too, so give the MQTT users only the topics that they need.
- Somebody who can write to the MQTT server can delete a firmware, or offer an older one that you signed. A device takes that one only if it is newer than its own.
- The signature protects updates over the air. Somebody who holds the device can still flash it over USB.

## What it needs

- **Two app partitions.** ESPHome and Arduino have them by default on boards with 4 MB of flash or more. In Arduino, don't pick a partition table without OTA, such as "Huge APP".
- **The rollback of the ESP-IDF bootloader.** ESPHome turns it on by itself when you add `updates`. Arduino has it on. In your own ESP-IDF project, set `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`. A device that was flashed over USB before you added `updates` needs USB once more, because the bootloader doesn't change over the air.
- **An MQTT server that keeps messages of 2000 bytes,** one for each 2000 bytes of firmware. Mosquitto does.
