# Run a device on a battery

A device on a battery sleeps almost all the time. It wakes, sends its values and sleeps again, so it needs no Wi-Fi and little power.

1. A timer or a pin wakes it.
2. It sends its new values. The bridge answers and passes them on to Home Assistant.
3. If a command is waiting, the device gets it now.
4. It sleeps again.

If no answer comes, it sends again, and then looks for the bridge on other Wi-Fi channels.

If a value still doesn't arrive, such as while Home Assistant restarts, the device wakes again after 1 minute, then after 2, 4, 8 and so on, but never later than its own time. So give a leak, door or motion sensor a time too, such as 6 hours, and not only a pin. An ESP32-C2 can't do this, because it forgets everything while it sleeps.

So a battery suits sensors, contacts and buttons. A light, a blind, a lock or a siren should listen all the time, so give it mains power.

## Set it up

This device sends its values every 10 minutes and sleeps in between:

<!-- tabs -->

```diff [ESPHome]
 espnow2mqtt_device:
+  sleep_when_delivered: true
+  expire_after: 30min
+
+deep_sleep:
+  run_duration: 20s   # at most, if the sensor fails or the bridge is away
+  sleep_duration: 10min
```

```diff cpp [Arduino]
   device.begin();
   device.set(temperature, temperatureRead());
+  device.sleep({.ms = 10 * 60 * 1000});
```

<!-- /tabs -->

A pin can wake it too, such as for a button or a door. The [examples](examples.md) with a battery show that for ESPHome, and [Wake pins](arduino.md#wake-pins) for Arduino.

On the [ready-made sensor](sensor.md#battery), turn on **Save battery** on its page in Home Assistant instead.

## How long the battery lasts {#battery-life}

The page of the device under **ESP-NOW** shows how long it is awake, such as **0.42 s every 10 min**. How often comes after the first few wakes, or after about six regular reports if you try its button or contact a lot at first. From version 0.46.0 of the bridge and the integration, it is an average over the last week, as soon as the device has run for one or two days. It starts again by itself after new firmware or a new battery, and in versions after 0.46.0 also after another time to sleep. From version 0.45.0, the page also says next to **Seen** that such a device sleeps between its reports, and how often it reports once it has done that regularly. Then press **Estimate** there, and enter the capacity of the battery and the current of your board in deep sleep. The page says for how many months that is enough, and if the time awake or deep sleep uses more.

If the device also reports its battery level in percent, the page says how long the rest lasts, such as **about 10 months left** at 90%. From version 0.46.0 of the integration, that is in the list of devices too, under the level.

It is only an estimate. It counts on 100 mA while the device is awake, 80% of the battery's capacity, and 4% that a lithium battery loses by itself in a month. Sensors that need power all the time come on top, so add their current to that of the board.

For the page, the bridge, the device and the integration all need a version that can do this. The [changelog](changelog.md) says which one.

## Make the battery last

- Sleep for as long as you can. A plant needs one value in an hour, not one in a minute.
- Pick a board with a low current in deep sleep. Power LEDs and voltage regulators on development boards can use more than the sleeping chip.
- Set a fixed 2.4 GHz channel in your router. If the channel changes, devices search for the bridge, and that costs battery.
- Use Arduino if the device wakes often, because it starts faster than ESPHome.
- In ESPHome, set `level: WARN` under `logger:` once the device works. On a board with a serial chip, each line of the log takes about 5 ms.
- A fault doesn't empty the battery. If the flash or the radio of a device that sleeps stops working, it tries again three times, then sleeps for a minute, then for 10 minutes, and then for an hour before each new try. A press of reset starts the quick tries again.
- An ESP8266 has [limits](boards.md#esp8266): it needs a wire to wake up, and it sleeps for about 3 hours at most. A weak battery that fails during [an update](updates.md#esp8266) can leave it dead.

## The current in deep sleep {#deep-sleep-current}

The estimate on the page needs this number. The best way is a power meter for small currents, between the battery and the board. If you have none, choose your board under **Estimate** (from version 0.46.0), and the page fills in a usual number:

| Board | In deep sleep | From |
|---|---|---|
| Adafruit ESP32-C6 Feather | 72 µA | [Measured by its maker](https://learn.adafruit.com/adafruit-esp32-c6-feather/low-power-use) |
| LilyGO T7-S3 | 35 µA | [A photo of its maker](https://github.com/Xinyuan-LilyGO/T7-S3#sleep-test) |
| Seeed Studio XIAO ESP32-C3 | 44 µA | [Its maker](https://www.seeedstudio.com/blog/2026/01/14/xiao-esp32-s3-c3-c6-comparison/) |
| Seeed Studio XIAO ESP32-C5 and ESP32-C6 | 15 µA | The same |
| Seeed Studio XIAO ESP32-S3 | 14 µA | The same |
| WEMOS LOLIN32 | 130 µA | [Measured on a battery](https://github.com/grillbaer/esp32-power-consumption-test) |
| Another board that is made for a battery | 10 to 150 µA | The page takes 100 |
| Another board, with a power LED that stays on | 5000 to 10000 µA | The page takes 5000 |

The numbers are for a battery at the board's battery connector, with nothing else on its pins. Through USB or the 5 V pin, a board often needs much more. A sensor that has power all the time comes on top.

## Show how full the battery is {#battery-level}

The **ESP-NOW** page shows the level of every battery and warns below 15%. For that, a device needs a sensor with the device class `battery`.

Many boards have no way to measure their battery. Then connect two equal resistors, such as 220 kΩ each, in a row between the battery's plus and GND, and connect the point between them to an analog pin. The pin then gets half of the voltage, which it can take. A capacitor of 100 nF between that pin and GND makes the value steadier. On an ESP32 use one of the pins 32 to 39, because the others don't work together with the radio. [Pins](boards.md#pins) has them for the other chips.

This is for a lithium battery of 3.7 V. Add it to your ESPHome config:

```yaml
sensor:
  - platform: adc
    id: battery
    name: Battery
    pin: GPIO34
    attenuation: 12db
    samples: 8
    update_interval: 100ms   # for a device that sleeps
    device_class: battery
    unit_of_measurement: "%"
    accuracy_decimals: 0
    entity_category: diagnostic
    filters:
      - multiply: 2          # for two equal resistors
      - calibrate_linear:    # from volts to percent
          method: exact
          datapoints:
            - 3.30 -> 0
            - 3.70 -> 15
            - 3.85 -> 50
            - 4.00 -> 80
            - 4.20 -> 100
      - clamp:
          min_value: 0
          max_value: 100
```

If `espnow2mqtt_device` has a list of your sensors, add it there too:

```diff
 espnow2mqtt_device:
-  sensors: [temperature]
+  sensors: [temperature, battery]
```

In Arduino, with `battery` from `device.add()`:

```cpp
const uint8_t battery = device.add({
    .key = "battery",
    .name = "Battery",
    .unit = "%",
    .device_class = "battery",
    .state_class = "measurement",
    .entity_category = "diagnostic",
});
device.begin();
const float volts = analogReadMilliVolts(34) * 2 / 1000.0f;
device.set(battery, constrain((volts - 3.4f) / 0.8f * 100, 0, 100));
```

A chip that can only tell if the battery is low works too: use a binary sensor with the device class `battery`.
