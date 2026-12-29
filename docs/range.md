# Extend the range

If a device is too far from the bridge, first look for a better place. If that isn't enough, add a relay or another bridge. For a device far outside, there is also [Long Range mode](#long-range-mode).

## Find a better place first {#place}

The **ESP-NOW** page shows the signal and the packet loss of each device. Often it is enough to:

- put the bridge in the middle of your devices, away from metal and from the inside of a cupboard. On a USB cable, a longer cable helps.
- turn the device, or move it a little, so that its antenna isn't against a wall or a battery.
- take a board with a better antenna. Some [small boards](boards.md#small-boards) have a weak signal.

To try places, open the device on the **ESP-NOW** page and select **Find a good place**. While that is open, the page shows live how well the bridge or the relay hears the device. Take your phone along, and look for a place with **Good** or **Excellent**.

- The bridge asks a device that is always on twice a second. **Answered** says how many of the last 10 checks got an answer. With 9 or 10, almost nothing gets lost. Under **Check the signal**, you can choose once or four times a second. With four, you see a change sooner while you walk around.
- A device on a battery sends something only when it wakes. At each place, press its button or its reset button.
- Turn on **Sound** to look at the device and not at the phone. You hear a beep for each answer, and it gets higher with a better signal. If you hear nothing, see if the phone is on silent.
- Behind a relay with an ESP8266, there is no signal to show, because that chip can't measure it. The page then goes by the answers: **Good** is 9 or 10 of the last 10 checks, **Fair** is 7 or 8, and **Weak** is less. The bars and the sound go by them too.
- If the bridge has a relay, you can compare the ways at the same place: under **Try a connection**, choose **Straight to the bridge** or a relay. If the device doesn't reach the bridge that way, the window says so. This is only a test, and the device keeps [its own connection](relay.md#choose). The bridge needs version 0.41.0 or later for it, and the device needs nothing new.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-place-dark.webp">
  <img width="420" src="./images/page-place-light.webp" alt="Find a good place: the signal of the garden sensor gets better from bar to bar and is excellent now, through the desk panel. Below, you can try another connection and turn on a sound.">
</picture>

It ends when you close it, so it costs no battery and no radio time afterwards. To choose how often it checks, and to get two answers a second, the bridge and the device need version 0.38.0 or later. For four a second, both need version 0.48.0 or later. An older device answers about once a second.

## A relay or another bridge? {#relay-or-bridge}

A relay is one of your normal devices that also helps others, such as a smart plug. It keeps doing its own work, so you don't need a board only for that. Another bridge is a second connection to Home Assistant, with devices of its own.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/sketches/range-dark.svg">
  <img width="560" src="./images/sketches/range-light.svg" alt="With a relay, a garden sensor reaches the bridge through a plug. With another bridge, a second building has a bridge and devices of its own, and both bridges talk to Home Assistant.">
</picture>

| | [A relay](relay.md) | [Another bridge](another-bridge.md) |
|---|---|---|
| Take it if | A few devices are out of range, such as in the garden | A place with Wi-Fi has many devices, such as a second building, or you have more than 64 |
| It needs | Mains power, no Wi-Fi | Wi-Fi, or a USB cable to the Home Assistant computer |
| How far it goes | Up to two relays in a row, not three | Anywhere with Wi-Fi |
| Devices belong to | The bridge that you have | The new bridge |
| Room for more devices | No, it counts as one of the 64 | 64 more |

**Not sure? Take [a relay](relay.md).** A spare board becomes one [from the browser](relay.md#browser). If two relays in a row don't reach far enough, add another bridge. You can use both together, and each bridge can have relays of its own.

## Long Range mode {#long-range-mode}

Most ESP32s have a slow radio mode that reaches farther, which Espressif calls Long Range. In the open, that is about twice as far. So a device at the end of the garden may reach the bridge without a relay in between.

This is new in version 0.37.0 and still an experiment. If you try it, [tell us](https://github.com/shakogegia/espnow2mqtt/issues/542) how far it reaches.

| | Long Range mode | [A relay](relay.md) |
|---|---|---|
| It needs | Nothing more | A device with mains power, halfway |
| Works with | An ESP32 on both sides, but not the ESP32-C2 | Any ESP32 or ESP8266 |
| Walls | Helps a little | Goes around them |
| Battery of the far device | Each packet takes about four times as long to send | Almost as without it |
| An update of the far device | Takes several times as long | Almost as fast as without it |

To use it:

1. [Update the bridge](bridge.md#updates) and the integration to version 0.37.0 or later.
2. On the **ESP-NOW** page, select **[Settings](bridge.md#settings)** on the bridge's card, and then **Turn on** next to **Long Range mode**. The bridge restarts. It still hears all your other devices, and they don't change.
3. Add the option to the device that is far away, and install it:

<!-- tabs -->

```diff [ESPHome]
 espnow2mqtt_device:
+  long_range: true
```

```diff cpp [Arduino]
 e2m::Esp32Device device({
     .name = "Garden",
+    .long_range = true,
 });
```

<!-- /tabs -->

4. Pair the device next to the bridge, if you haven't yet, and take it to its place.

**Connected through** on the device's page then says **Bridge, in Long Range mode**. If it doesn't, the device hasn't got an answer in this mode. It goes on in the normal one, and looks again now and then.

- An Arduino device needs version 3.2 or later of the ESP32 boards. With an older one, it stays in the normal mode, and its log says so.
- If **Long Range mode** isn't in the bridge's settings, the bridge has an older firmware or an ESP32-C2.
- If the bridge can't connect to your router or your MQTT broker after you turn it on, it turns the mode off again after 5 minutes.
- A relay can use it too, with the same option. Then the way between the relay and the bridge can be longer. A device behind it can use the mode if the relay has the option.
