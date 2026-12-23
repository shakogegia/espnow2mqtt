# First test on real hardware

So far the code has only run in simulations. This is the order in which to try it. Stop at the first step that fails and keep the log.

You need two ESP32-C3 boards, USB cables that carry data, a running MQTT broker, and Home Assistant with its MQTT integration connected to that broker.

## 1. Flash the bridge

1. Get the code. You also need `make`, Python 3 and [PlatformIO](https://platformio.org/install/cli).

   ```
   git clone https://github.com/shakogegia/espnow2mqtt.git
   cd espnow2mqtt
   ```

2. Fill in `firmware/secrets.yaml`. If it doesn't exist, copy it from `secrets.example.yaml`. Git ignores it.
3. Connect the first board and run this from the repo root:

   ```
   make bridge
   ESPHOME_DATA_DIR=$PWD/build/esphome build/esphome-venv/bin/esphome run firmware/bridge.yaml
   ```

4. Wait for Wi-Fi and MQTT to connect in the log.

**Expected:** Home Assistant shows a device named `espnow2mqtt bridge` with **Permit join**, **Pairing code**, **Last pairing** and **Connectivity**. Connectivity is on.

If the log says `Setup failed`, the bridge can't use its flash or its radio.

## 2. Pair a device

1. Turn on **Permit join**. It stays on for 2 minutes.
2. Hold the second board within about a meter of the bridge and run `pio run -d examples/mains -t upload -t monitor`. If the monitor stays empty, enable the `build_flags` line in `examples/mains/platformio.ini`.

**Expected:** the monitor prints `paired`, and **Mains example** appears in Home Assistant within a few seconds. **Permit join** turns off by itself.

**Last pairing** says why the bridge refused a device. For `TooFarAway`, move closer.

## 3. Try both directions

| Do this | Expected |
|---|---|
| Wait 10 seconds | **Uptime** changes |
| Press BOOT briefly | The **Button** event fires once |
| Turn the **LED** switch on and off | The LED follows at once. On boards whose LED is wired the other way round, it does the opposite |
| Unplug the device for over a minute | **Uptime** becomes unavailable |
| Plug it in again | It comes back without pairing |
| Restart Home Assistant | The **LED** switch keeps its state |
| Restart the bridge | The device reports again within a few seconds |
| Change the Wi-Fi channel in the router | The device finds the bridge again. Then set the channel to a fixed one |

To test actions and watched states, follow [Home Assistant setup](home-assistant.md) first. The example calls `light.toggle` on `light.desk` and watches `sun.sun`, so change those names to entities that you have.

## 4. Try deep sleep

1. Turn on **Permit join** and run `pio run -d examples/battery -t upload -t monitor`. If you reuse the second board, it keeps its pairing and **Mains example** turns into **Battery example**.
2. Connect GPIO 4 to GND and disconnect it.

**Expected:** the device wakes on each change, updates **Contact** and sleeps again. **Contact** is also right when you connect and disconnect the wire quickly. A new **Report interval** arrives at its next wake.

While the chip sleeps, its USB port can disappear. To flash it again, hold BOOT while you press reset.

## 5. Things only hardware can answer

- The range, and the share of lost packets. See **Signal strength** and **Packet loss** on the device's page.
- How long the device is awake for one report, and the current in deep sleep. This needs a power meter for small currents.
- The bridge's free memory with many devices.
- Whether the channels 12 and 13 work, if your router uses one of them.

## 6. Clean up

Press **Forget** on a device's page. The device leaves Home Assistant, and its key is deleted. The device itself doesn't know that. To pair it again, turn on **Permit join** and hold BOOT: for 3 seconds with the mains example, or right after a reset with the battery example.
