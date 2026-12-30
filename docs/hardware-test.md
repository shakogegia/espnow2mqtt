# Hardware test

This checklist is for people who work on espnow2mqtt or want to help test it. It tries everything once on real boards. Follow the order. Stop at the first step that fails and keep the log.

You need two ESP32 boards, USB cables that carry data, an MQTT broker, and Home Assistant with its MQTT integration connected to that broker. For the Arduino examples below you also need a [copy of the repo and PlatformIO](arduino.md#copy-of-the-repo).

## What has already worked on real boards {#results}

As of December 28, 2026, with the versions 0.12.0 to 0.14.0 unless noted:

| What | Boards |
|---|---|
| A bridge installed from the browser, over Wi-Fi and over USB, and its update from the **ESP-NOW** page over Wi-Fi | ESP32-C3 |
| Changing that bridge from Wi-Fi to USB. It kept its devices | ESP32-C3 |
| A new board that [replaced a bridge](backup.md#replace-a-broken-bridge). All three devices came back without pairing, within 5 minutes (December 28, 0.38.0, on USB and channel 1) | ESP32-C6 with an external antenna, as the new bridge |
| The bridge's LED, for a normal LED | ESP32-C3 |
| Pairing, values, a button and an LED switch | ESP8266 (from 0.4.1 on), ESP32-C3 |
| 0% lost packets over 41 minutes, at -63 dBm (0.8.0) | ESP8266 |
| The [battery example](examples.md) for ESPHome, with a battery level. It paired without a reset, is awake for 0.18 seconds each time, and wakes from a pin. **Contact** was right also with several changes within two seconds (0.44.0) | ESP32-S3 |
| Two devices behind a relay | ESP32-S3 as the relay |
| An ESP32-C3 behind a relay | ESP8266 as the relay |
| New firmware over ESP-NOW, directly and through the relay, in about 2 minutes | ESP32-C3 |
| Several updates of an [ESP8266](updates.md#esp8266) over ESP-NOW, the first at -76 dBm (0.18.0, with a bridge on 0.17.0) | ESP8266 |
| A button that controls a light directly, also while Home Assistant is stopped (0.14.0, with a bridge on USB) | ESP8266 and ESP32-C3 |

On a USB bridge, the devices followed to the channels 6 and 11. With an ESP32-C3 as the bridge, they [didn't follow to channel 1](https://github.com/shakogegia/espnow2mqtt/issues/311), and with an ESP32-C6 they did (0.38.0).

[This list](https://github.com/shakogegia/espnow2mqtt/issues/172) has more to try. If you do one of them, please write there what you see.

## 1. Flash the bridge

[Install it from your browser](flash.md), or [with ESPHome](install.md) and then watch the bridge's log until Wi-Fi and MQTT connect.

To test the code in your copy instead of the code on GitHub, copy `firmware/secrets.example.yaml` to `firmware/secrets.yaml` and fill it in. Then build and flash the bridge:

```
make bridge CHIP=esp32
ESPHOME_DATA_DIR=$PWD/build/esphome build/esphome-venv/bin/esphome -s source ../components -s chip esp32 run firmware/bridge-chip.yaml
```

**Expected:** Home Assistant shows a device named `ESP-NOW Bridge` with **Pair new devices**, **Pairing code**, **Last pairing result** and **Connection**. **Connection** is on.

If the log says `Setup failed`, the bridge can't use its flash or its radio.

## 2. Pair a device

1. Turn on **Pair new devices**. It stays on for 2 minutes.
2. Hold the second board within about a meter of the bridge and run `pio run -d examples/mains -e esp32 -t upload -t monitor`. For another chip, replace `esp32` with a name from `examples/mains/platformio.ini`, such as `esp32-s3`. If the monitor stays empty, turn on the `build_flags` line in that file.

**Expected:** the monitor prints `paired`, and **Mains example** appears in Home Assistant within a few seconds. **Pair new devices** turns off by itself.

**Last pairing result** says why the bridge refused a device.

## 3. Try both directions

| Do this | Expected |
|---|---|
| Wait 10 seconds | **Uptime** changes |
| Press BOOT briefly | The **Button** event fires once |
| Turn the **LED** switch on and off | The LED follows at once. Boards wire their LED in different ways, so on some it does the opposite or stays off |
| Unplug the device for over 5 minutes | **Uptime** becomes unavailable after a minute, and the **LED** switch after 5 |
| Plug it in again | It comes back without pairing |
| Restart Home Assistant | The **LED** switch keeps its state |
| Restart the bridge | The device reports again within a few seconds |
| On a USB bridge, select **Settings** on its card, then **Change** next to **Wi-Fi channel** | After a few seconds, the page suggests a channel. The devices keep reporting, and their packet loss stays low |
| Change the Wi-Fi channel in the router | The device finds the bridge again. Then set the channel to a fixed one |

To test actions and watched states, set up the [integration](integration.md) or [the blueprint](device-actions.md#run-actions-with-the-blueprint) first. The example calls `light.toggle` on `light.desk` and watches `sun.sun`, so change those names to entities that you have.

## 4. Try deep sleep

1. Turn on **Pair new devices** and run `pio run -d examples/battery -e esp32 -t upload -t monitor`, with your chip again. If you reuse the second board, it keeps its pairing and **Mains example** turns into **Battery example**.
2. Connect GPIO 4 to GND and disconnect it.

**Expected:** the device wakes on each change, updates **Contact** and sleeps again. **Contact** is also right when you connect and disconnect the wire quickly. A new **Report interval** arrives at its next wake.

While the chip sleeps, its USB port can disappear. To flash it again, hold BOOT while you press reset.

## 5. Try the rest

Each of these is separate, so pick what you need.

| Do this | Expected |
|---|---|
| [Install the ready-made sensor](sensor.md) with a sensor on SDA and SCL, and then connect a contact, too | Home Assistant first shows only what the sensor measures. **Contact** follows after it was closed once |
| Turn on **Save battery** on that device | It sleeps, reports every 5 minutes, and at once when the contact changes. Turned off again, it stays awake after its next report |
| [Send new firmware](updates.md) to an ESP32 device | It installs under **Firmware**, restarts and reports again. Please write down how long it took, as the recent activity on the page says |
| Take the power off in the middle of that | The device starts with the old firmware |
| [Send new firmware](updates.md#esp8266) to an ESP8266 device, with a USB cable at hand | The same as on an ESP32. After 100%, it is away for some seconds. Please write down how long |
| Take the power off in the middle of that download, before 100% | The device starts with the old firmware |
| Let a button [control a light directly](direct-control.md), and stop Home Assistant | Each press still toggles the light at once |
| Stop the MQTT server too, and wait a minute | The same. When the server is back, Home Assistant shows the right state |
| Let a sensor turn on a light directly, and off again a minute after that ends. Restart the bridge while the light is on | The light goes off a minute after the sensor says that it is over |
| Update a bridge from the browser twice, over Wi-Fi or USB, and read its log during the second time. The first update can still come from a version without the check | The log says that the signature of the new firmware is right. After each update, the bridge starts once and doesn't restart again |
| [Replace the bridge](backup.md#replace-a-broken-bridge) with another board | All devices come back without pairing |
| [Add a second bridge](another-bridge.md) and pair a device with it | The device moves, and its entities stay the same |
| [Move](another-bridge.md#move) a device that is always on, and one that sleeps, to the second bridge | Both report there, the first one within seconds, and their controls work |
| Move a device to a bridge that it can't reach | It is back at the old bridge after about 10 seconds, or after its next wakes if it sleeps |
| Make a mains device a [relay](relay.md), and take a paired device out of the bridge's range | **Connected through** shows the relay within a few minutes, and values and commands still arrive |
| Turn on [Long Range mode](range.md#long-range-mode) for the bridge and for one device, and take that device away until it is lost. Do the same without the mode | The bridge comes back within a minute. **Connected through** says **Bridge, in Long Range mode**, the device gets farther than without it, and the other devices work as before |
| Unplug that relay | The device can't be reached. It comes back when the relay does |
| Flash `examples/remote` and press each button | The device wakes and the right event fires |

## 6. Things only hardware can answer

- The range, and the share of lost packets. See **Signal strength** and **Packet loss** on the device's page.
- How long the device is awake for one report, and the current in deep sleep. This needs a power meter for small currents.
- The bridge's free memory with many devices.
- Whether the channels 12 and 13 work, if your router uses one of them, or if you [choose one](bridge.md#channels-12-and-13) for a bridge on a cable.

## 7. Clean up

Press **Forget device** on a device's page. The device leaves Home Assistant, and its key is deleted. The device learns that when it next sends something, and then looks for a bridge again. To pair it again, turn on **Pair new devices**. Press reset on the battery example first.
