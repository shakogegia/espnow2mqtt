# Pair a device

Pairing gives a device its own key and tells it which bridge is its own. You do it once for each device, after you [connected it with ESPHome](esphome.md) or [with Arduino](arduino.md).

1. In Home Assistant, select **Pair new device** on the **ESP-NOW** page and then **Start pairing**, or turn on **Pair new devices** on the bridge's page. You have 2 minutes.

   <picture>
     <source media="(prefers-color-scheme: dark)" srcset="./images/page-pairing-dark.webp">
     <img width="260" src="./images/page-pairing-light.webp" alt="The page looks for a device for two minutes, and says to power the device now, close to the bridge, or to press its reset button.">
   </picture>

2. Hold the device within about a meter of the bridge and turn it on. If it is already on, press its reset button, which is called **RST** or **EN** on most boards. A new device looks for a bridge by itself: on mains power until it finds one, and on a battery for a minute after it starts. A device that was paired before needs [its button](#pair-a-device-again).

The device appears in Home Assistant within a few seconds. The **ESP-NOW** page then asks for its name and its area. The name helps if you have more devices with the same firmware. A device that names its area is in it already, with `area` under `esphome:` in ESPHome or with `.area` next to `.name` in Arduino. After that you can put it where you need it.

## Use a pairing code {#code}

Without a code, a new device takes the first bridge that answers, and that could be a stranger's. With a code, it pairs only with a bridge that has the same one. Give one to every device that opens a door or belongs to an alarm.

1. Make up 6 random digits, not something like `123456`, and add them to the device:

<!-- tabs -->

```diff [ESPHome]
 espnow2mqtt_device:
+  pairing_code: "******"   # your 6 digits, in quotes
```

```diff cpp [Arduino]
 e2m::Esp32Device device({
     .name = "Front door",
+    .pairing_code = "******",  // your 6 digits
 });
```

<!-- /tabs -->

2. Install its firmware again.
3. Pair the device as above. The page asks for the code when the device needs it. You can also enter it before you start, under **The device has a pairing code**.

Nobody can find the code by listening, and an attacker near you gets only 10 tries while pairing is on. This needs version 0.21.0 or later on the bridge and on the device. With an older bridge, use at least 16 random characters. An older device with a code can't pair with a newer bridge until you update it, but it stays paired if it already is.

## Pair a device again

A paired device keeps the key of its bridge and talks to that bridge only. It doesn't look for another one by itself, or anyone nearby could take it over. So you have to tell the device to pair again if:

- you erased the bridge or replaced it, and there was no [backup](backup.md#backup-of-the-bridge) to restore. With a backup, the devices come back by themselves.
- you want to use the device with another bridge that can't [take it over](another-bridge.md#move), such as one in another home.

This is how:

1. In Home Assistant, start pairing as above.
2. Hold the device within about a meter of the bridge, and use its button. With our examples and the test device:

   | Device | What to press |
   |---|---|
   | ESP32 on mains power, the test device and the ready-made sensor | Hold **BOOT** for 3 seconds, then let go |
   | ESP8266 on mains power | Hold **FLASH** for 3 seconds, then let go |
   | ESP32 on a battery | Press reset and let go. Then hold **BOOT** right away for 2 seconds |
   | ESP8266 on a battery | Turn the power off and on. Then hold **FLASH** right away for 2 seconds |

BOOT and FLASH are small buttons on most boards. Both are the same kind of button, and the name depends on the board. Don't hold it while the board starts, because that starts the mode for installing firmware. If this happens, press reset.

Your own device needs [a button or another way to start pairing](esphome.md#pair-button). A device that you removed with **Forget device** looks for a bridge by itself, so it needs no button.

If a device has neither, connect it over USB, erase it with `esptool erase-flash` and install its firmware again. It then starts as a new device.

## Replace a broken device {#replace}

If the board of a device breaks, a new one can take its place. Your automations, dashboards and the history then go on as before.

1. Install the same firmware on the new board, and pair it as above. In Home Assistant it is a second device at first.
2. On the **ESP-NOW** page, open the old device, select **Settings**, and then **Replace** next to **Another board**. In version 0.39.0, **Replace** is on the card of the device. Before that, it is the icon with two arrows.
3. Choose the new device. The page shows which entities take over the old IDs, and which ones go away because the new device doesn't have them.
4. Select **Replace**. The bridge forgets the old device.

The new device also gets the name, the area and the labels of the old one, and [what it controls without Home Assistant](direct-control.md) moves with it. Its entities need the same names as the old ones, so this also works with another chip or a changed config. If the old device was allowed to run actions in Home Assistant, the page asks you again for the new one.

## A device doesn't pair

**Last pairing result** on the bridge's page says what happened:

| Last pairing result | What to do |
|---|---|
| `No device asked to pair in time` | **Pair new devices** turns off after 2 minutes. Turn it on again, then take the device's power off and on |
| `Refused …: too far away` | Hold the device within a meter of the bridge. A relay doesn't help here. If it is that close already, its signal is weak: turn it, and keep metal away from its antenna. A bridge no newer than 0.12.0 also refuses [some small boards](boards.md#small-boards) that are close enough, so update it |
| `Refused …: the bridge is full` | The bridge holds 64 devices, or 32 before version 0.40.0. Update it, or press **Forget device** on one that you don't use |
| `Refused …: the bridge has too little free memory left for it` | [Add another bridge](another-bridge.md) for the device. [How many devices a bridge can take](boards.md#limits-of-one-bridge) depends on its chip and on their sensors |
| `Refused …: it is already paired` | The bridge has a device with this address. If it is yours and lost its key, press **Forget device** on its page, then pair it again |
| `Refused …: it has another version` | Update the bridge and flash the device again, both with the same version of espnow2mqtt |
| `Refused …: it has a pairing code` | [Enter the code](#code) of the device, then try again |
| `Refused …: it has no pairing code, start again without one` | Start pairing again and leave the code empty |
| `Refused …: … too old for one, so update it first` | Start again without a code if the device has none. Otherwise install its firmware again over a cable, so that it gets the newest espnow2mqtt |
| `Refused …: too many tries with a wrong code` | Check the code of the device, then start again. If it was right, somebody else near you may have tried |
| `Device … did not finish` | If the device has a pairing code, check that you entered the same one. Then try again, and take the device's power off and on. After wrong codes it waits before it looks again |
| `Paired, but can't show its entities` | The message ends with the reason. Correct the device's config and flash it again |
| `The bridge lost its keys` | [Pair every device again](#pair-a-device-again), unless the bridge restores them from its backup |

If nothing happens at all:

- A device that was paired with another bridge doesn't look for a new one by itself. If you have both bridges, [move it](another-bridge.md#move). Otherwise, [pair it again](#pair-a-device-again) with its button.
- After **Forget device**, a device on a battery looks for a bridge only when its power comes on, or on an ESP32 also after a reset. If the bridge restarted before the device sent something, the device doesn't know that it was forgotten. Start pairing on the device then too.
- A device on a battery looks for a bridge for only a minute. Turn on **Pair new devices** first, then take its power off and on. On an ESP32 you can also press reset, but a sleeping ESP8266 takes that for a normal wake.
- If the bridge is on a USB cable, its channel may work badly where you are. [Try another one](troubleshooting.md#usb-channel).
- Some small boards [distort their own signal](boards.md#small-boards), so the bridge never hears them. Firmware up to version 0.12.0 has no answer to that, so install a newer one on the device.
- Opening the log over USB restarts some boards. That does no harm: a new device then starts to look again.
- If the device has a pairing code, type the same code into **Pairing code** on the bridge's page.
