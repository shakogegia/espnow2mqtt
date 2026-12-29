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

The page of the device under **ESP-NOW** shows how long it is awake, such as **0.42 s every 10 min**. How often comes after the first few wakes, or after about six regular reports if you try its button or contact a lot at first. From version 0.46.0 of the bridge and the integration, it is an average over the last week, as soon as the device has run for one or two days. Until then, the estimate can still change a little, and the page says so in versions after 0.47.0. They take the typical time of the last 10 wakes for these first days, so that one long wake doesn't change it. The average starts again by itself after another time to sleep (versions after 0.46.0), and if the device is awake for much longer or shorter three times in a row. Up to version 0.48.0, it also starts again after new firmware or a new battery. Later versions keep it then, and leave out the worst hours of the week, such as a search for a bridge that was off. From version 0.45.0, the page also says next to **Seen** that such a device sleeps between its reports, and how often it reports once it has done that regularly. Then press **Estimate** there, and enter the capacity of the battery and the current of your board in deep sleep. The page says for how many months that is enough, and how much of the battery goes to the time awake and to deep sleep.

If the device also reports its battery level in percent, the page says how long the rest lasts, such as **about 10 months left** at 90%. A full battery lasts longer than that, and the text below says how long. From version 0.46.0 of the integration, that is in the list of devices too, under the level.

It is only an estimate. It counts on 100 mA while the device is awake and 80% of the battery's capacity. Sensors that need power all the time come on top, so add their current to that of the board.

A lithium battery also loses a part of its capacity by itself. At room temperature, that is [about 1 to 3% in a month](https://www.el-cell.com/what-is-the-self-discharge-rate-of-a-lithium-ion-battery/), and its protection circuit needs [a few µA](https://sites.units.it/carrato/didatt/ESD_web/doc/power/batteries/lp503759is3.pdf) more. The page counts 3% for both (4% up to version 0.47.0). For 2000 mAh, that is as much as 80 µA all the time. So if a device needs very little, most of the battery goes there, and a longer sleep helps less than you may expect. Heat makes it lose more.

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

The estimate on the page needs this number. The best way is to measure it. If you can't, choose your board under **Estimate** (from version 0.46.0), and the page fills in a typical number. Versions after 0.46.0 have all the boards of [this table](#boards), grouped by maker, and remember which one you chose.

A typical number is a good start, but yours can differ with the version of the board and what you connect to it. A sensor that has power all the time comes on top.

### Measure it {#measure-deep-sleep}

You need a power meter for small currents, or a multimeter with a µA range.

1. Unplug USB. Through USB, a board often needs much more.
2. Put the meter between the plus of the battery and the board, in series.
3. With a multimeter, connect a wire across its two leads, because its µA range can't carry the current of a device that is awake.
4. Wait until the device sleeps. Then take the wire away and read the current.
5. Put the wire back before the device wakes up.

Leave your sensors connected, so that they count too. Then choose **Enter my own value** and enter the number.

If it is above 1000 µA, look for a power LED on the board, for a serial chip that stays on, or for a sensor that never sleeps.

### Typical values of boards {#boards}

The numbers are for a battery at the board's own connector, with nothing else on its pins, unless the note says something else.

<BoardCurrents />

### Add your board {#add-your-board}

You measured a board, or its maker says a number? Then others can use it too. Open a [board report](https://github.com/shakogegia/espnow2mqtt/issues/new?template=board.yml) with the exact name of the board, the current, and how it got its power.

Or add it yourself. The page and this table both come from one file, [boards.js](https://github.com/shakogegia/espnow2mqtt/blob/main/custom_components/espnow2mqtt/frontend/boards.js), and each board is a few lines in it. Every number needs a link to where it is from, which can be your board report.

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
