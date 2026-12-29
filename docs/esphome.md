# Connect an ESPHome device

If you know ESPHome, you know almost everything already. A device for the bridge has a normal ESPHome config, with your sensors, switches and automations. Only the network part changes: instead of Wi-Fi, it has `espnow2mqtt_device`.

You need a [bridge](bridges.md) that works, an ESP32 with Wi-Fi or an [ESP8266](boards.md#esp8266), a USB cable, and ESPHome 2026.12 or later, for example as the Home Assistant app.

No config yet? [Start with a new device](#first-device).

## 1. Change the config {#change}

[**Convert an existing config**](https://shakogegia.github.io/espnow2mqtt/convert) does this step for you: paste it, and you get the one for the bridge. It runs in your browser, and nothing is sent.

Or do it by hand. Take the config that you have. Remove the lines with a minus, add those with a plus, and keep the rest:

```diff
 esphome:
   name: garden
   friendly_name: Garden

 esp32:
   variant: esp32

-wifi:
-  ssid: !secret wifi_ssid
-  password: !secret wifi_password
-
-api:
-
-ota:
-  - platform: esphome
-
-captive_portal:
-
+external_components:
+  - source: github://shakogegia/espnow2mqtt@stable
+    refresh: 0s
+    components: [espnow2mqtt_device]
+
+espnow2mqtt_device:
+
 i2c:
   sda: GPIO21
   scl: GPIO22

 sensor:
   - platform: sht3xd
     temperature:
       name: Temperature
     humidity:
       name: Humidity
```

Everything that has a `name` shows up in Home Assistant, with its unit and icon. If your config also has one of these, ESPHome refuses it until you change it:

| In your config | Do this |
|---|---|
| `captive_portal`, `mqtt`, `web_server`, `http_request`, `improv_serial`, `bluetooth_proxy` | Remove it, because it needs a network |
| `safe_mode`, also as a button or a switch | Remove it, because it waits for an update over Wi-Fi |
| The sensors `wifi_signal` and `wifi_info`, and the binary sensor `status` | Remove them. In Home Assistant, the bridge gives each device the sensors **Signal strength**, **Packet loss** and **Last seen**, and the entities of a device are unavailable while it is away. The [ESP-NOW page](home-assistant.md) shows the same |
| `platform: homeassistant` under `sensor`, `text_sensor` or `binary_sensor` | Change it to `platform: espnow2mqtt_device`, which [reads the state](device-actions.md#read-a-state) through the bridge |
| `platform: homeassistant` under `switch`, `number`, `select`, `button` or `text` | Change it to `platform: espnow2mqtt_device`, which [controls the entity](device-actions.md#control-an-entity) through the bridge. A select also needs its `options` |
| `platform: homeassistant` under `light` | Remove it. A `switch` as above turns the light on and off |
| `homeassistant.action` or `homeassistant.service` | Use [`espnow2mqtt_device.call`](#options). It takes one entity, so an action for several entities becomes one for each. `data_template` and `variables` [stay as they are](device-actions.md#templates) |
| `homeassistant.event` | Use [`espnow2mqtt_device.event`](device-actions.md#fire-an-event), which fires the same event |
| `actions` under `api` | Move them to the [`actions`](types.md#actions) of `espnow2mqtt_device`. In Home Assistant they get a new name |
| `api.connected` or `wifi.connected` in a condition | Ask [if the bridge answers](#connected) with `espnow2mqtt_device.connected` |
| `on_connect` and `on_disconnect` under `wifi`, `on_client_connected` and `on_client_disconnected` under `api` | Move their actions to [`on_connect` and `on_disconnect`](#connected) of `espnow2mqtt_device`. They run when the bridge answers, and when it stops |
| `platform: homeassistant` or `sntp` under `time` | [Take the time from the bridge](types.md#dates-and-times) with `platform: espnow2mqtt_device` |

Does the device send video, sound or other large data? Then leave it on Wi-Fi. ESP-NOW is for short messages.

## 2. Install it

Connect the board to your computer over USB, select **Install** and then **Plug into this computer**. ESPHome also offers **On the network**, but a device without Wi-Fi can't get anything that way. Later, a new version can [come over ESP-NOW](updates.md) instead.

If you want that, add your key before you install, so you need the cable only once. On the **ESP-NOW** page, select **Pair new device**, **Create it in ESPHome** and **Get the lines for its YAML**, and copy the lines with the key. Without an ESPHome that Home Assistant knows, the page has **Prepare it in ESPHome** instead. An ESP8266 needs [one more line](updates.md#esp8266), and for it such an update has a risk.

ESPHome can show the device as offline or unknown afterwards. That is normal, because it has no Wi-Fi.

## 3. Pair it

1. In Home Assistant, select **Pair new device** on the **ESP-NOW** page. You have 2 minutes.
2. Hold the device within about a meter of the bridge, and wait a few seconds. If nothing happens, press its reset button (**RST** or **EN**).

You do this once for each device. The device appears in Home Assistant with everything that has a name:

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-device-dark.webp">
  <img width="420" src="./images/page-device-light.webp" alt="The values and controls of a device: LED on, brightness 60, mode comfort, and a restart button.">
</picture>

[Pair a device](pairing.md) has more about it, also for when [it doesn't work](pairing.md#a-device-doesn-t-pair).

## 4. Replace the old device {#replace}

If Home Assistant had this device over Wi-Fi before, it now has it twice. The device can take over from the one under ESPHome:

1. Open the device on the **ESP-NOW** page and select **Replace the old one**. The page shows what the device takes over.
2. Under **Settings > Devices & services**, open **ESPHome** and delete the old device there. Home Assistant only removes it from ESPHome when you do that yourself.

As soon as the old device is gone, this happens:

- The entities get their old entity IDs, names and settings back, so your automations, dashboards and history go on as before. An entity needs the same `name` in the config for that.
- The device gets its old name, area and labels.

Keep this order. If you delete the old device first, Home Assistant no longer knows what it had.

An automation can also use the device itself and not one of its entities. The page names those before you confirm. Open them afterwards and choose the device again.

## Add a button to pair it again {#pair-button}

A paired device stays with its bridge. To [pair it again](pairing.md#pair-a-device-again), for example with another bridge, it needs a way to start that. Most boards have a **BOOT** button that you can use. This is for a device that is always on:

```yaml
binary_sensor:
  - platform: gpio
    id: boot
    pin:
      number: GPIO0   # GPIO9 on the C2, C3, C6 and C61, GPIO28 on the C5
      inverted: true
      mode: INPUT_PULLUP
      ignore_strapping_warning: true
    on_click:
      min_length: 3s
      max_length: 60s
      then:
        - espnow2mqtt_device.pair:
```

The [examples with a battery](examples.md) have one for a device that sleeps.

## Let it show which one it is {#identify}

With several boards that look the same, it helps if one can blink. Give it a button with the class `identify`, and an LED:

```yaml
output:
  - platform: gpio
    id: led
    pin: GPIO2   # the pin of your board's LED

button:
  - platform: template
    id: identify
    name: Identify
    device_class: identify
    entity_category: config
    on_press:
      - repeat:
          count: 10
          then:
            - output.turn_on: led
            - delay: 250ms
            - output.turn_off: led
            - delay: 250ms
```

The device's page under **ESP-NOW** then has a button **Show which one it is**. The device can also do something else, such as beep.

A device that sleeps blinks when it next wakes. It has to stay awake for that, so put `deep_sleep.prevent: sleeping` before the `repeat` and `deep_sleep.allow: sleeping` after it. `sleeping` is the `id` of your `deep_sleep`.

Without such a button, press any button of the device: [Recent activity](home-assistant.md#recent-activity) shows which one it was.

## Notice that the bridge is gone {#connected}

A device can do something by itself while the bridge doesn't answer, such as turn a heater off or show it on a display:

```yaml
espnow2mqtt_device:
  on_connect:
    - logger.log: "The bridge is there"
  on_disconnect:
    - switch.turn_off: heater
```

In an automation, the condition `espnow2mqtt_device.connected` asks for the same. In a lambda, it is `id(bridge).is_connected()`, if you put `id: bridge` under `espnow2mqtt_device`.

- A device that is always on asks the bridge at least once a minute, so it takes up to about a minute to notice.
- After each start, and so after each deep sleep, the device is not connected until the first answer.
- The bridge also answers while Home Assistant or the MQTT broker is away. To notice that too, [read a state](device-actions.md#read-a-state), such as one that an automation changes every few minutes.
- ESPHome's [`status_led`](https://esphome.io/components/status_led/) blinks while a device that is always on can't reach the bridge, or isn't paired yet.

## Start with a new device {#first-device}

The **ESP-NOW** page makes the config for you:

1. Select **Pair new device** and then **Create it in ESPHome**.
2. Enter a name and choose [the chip of your board](boards.md). Do you want to [update it without the cable](updates.md) later? Then also select **Make a key**, if the page offers it.
3. Say what it is, such as **A door or a window** or **A button**. The page then starts from [an example](examples.md). With **Something else**, you get a config with a first sensor, and add your own parts.
4. Select **Create**. Your device is now in ESPHome, with everything for the bridge and a button to [pair it again](#pair-button).
5. Open it in ESPHome. The first lines of an example say what to connect, and which pins to set.

This needs an ESPHome that Home Assistant knows: its own app, or one whose address is in the [options](updates.md#esphome-address) of the integration. It never replaces a config that is there.

Or do it by hand: in ESPHome, select **Create device**, **Advanced set up options** and **Empty Configuration**. Enter a name, and replace the config that you see with this. Set `variant` to [the chip of your board](boards.md), in lowercase and without the dash, such as `esp32s3`.

```yaml
esphome:
  name: my-sensor
  friendly_name: My sensor

esp32:
  variant: esp32
  framework:
    type: esp-idf

external_components:
  - source: github://shakogegia/espnow2mqtt@stable
    refresh: 0s
    components: [espnow2mqtt_device]

logger:

espnow2mqtt_device:

sensor:
  - platform: internal_temperature
    name: Chip temperature
```

Then [install](#_2-install-it) and [pair](#_3-pair-it) it like any other. **My sensor** appears in Home Assistant with the temperature of its chip. Add your own parts from [ESPHome's list](https://esphome.io/components/), or start from one of the [examples](examples.md).

## Which code a device gets {#source}

`source: github://shakogegia/espnow2mqtt@stable` takes the code of the latest release, the same one that the bridge and the integration have. With `refresh: 0s`, ESPHome looks for a newer release each time it builds.

| After the `@` | The device gets |
|---|---|
| `stable` | The latest release. Use this |
| `main` | The newest code, also what isn't released yet. Older configs have it, and they keep working. Change it to `stable` when you next edit the file |
| A version, such as `v0.28.1` | That release, always. The page [can't update](updates.md#new-version) such a device |

## Options {#options}

To choose what Home Assistant sees, list the entities by their `id`. Then the others stay on the device. This is also where the options go:

```yaml
espnow2mqtt_device:
  pairing_code: !secret pairing_code   # optional, such as 6 random digits
  expire_after: 30min                  # optional
  sensors: [temperature]
  switches: [relay]
  watch:
    - entity_id: light.desk
      on_value:
        - logger.log: "The light has changed"
```

[Device types](types.md) has all the lists.

- A device can have 64 entities, and each thing that a light, a cover, a fan, a siren, a robot, a humidifier, a water heater or a thermostat can do counts as one more. The names, units and icons of all of them together can have 4,096 bytes, which is enough for about 64 sensors. A bridge with a version before 0.33.0 takes only half of that, or about 35 sensors, so [update the bridge](bridge.md#updates) before you install such a device. ESPHome refuses a config with more, and says how many to leave out. Give `internal: true` to entities that you don't need in Home Assistant. A device that needs more than this stays on Wi-Fi.
- A few details of ESPHome don't reach Home Assistant: the separate brightness of a color and of a white light that are on together, the away mode and the two targets of a water heater, and everything after the first 63 bytes of a text.
- The `area` under `esphome:` counts as on Wi-Fi. Home Assistant puts a new device into that area, and makes the area if it isn't there. A current Home Assistant also starts the entity IDs with it, such as `sensor.kitchen_meter_power`. All of that happens only when Home Assistant sees the device for the first time. Later you move it on the [ESP-NOW page](home-assistant.md). It needs a bridge with version 0.37.0 or newer. One from 0.32.0 on leaves the area out, and **an older one refuses the whole device**. So update the bridge first.
- With a `pairing_code`, the device pairs only with a bridge that has the same code. [Use a pairing code](pairing.md#code) says how.
- `watch` gives a state of Home Assistant to an automation. A sensor can also [have that state](device-actions.md#read-a-state).
- The action `espnow2mqtt_device.call` runs a Home Assistant action, `espnow2mqtt_device.event` [fires an event](device-actions.md#fire-an-event) there, and `espnow2mqtt_device.pair` starts pairing.
- `sleep_when_delivered: true` goes to deep sleep as soon as every sensor has a value and everything is delivered. It needs ESPHome's `deep_sleep` with a `run_duration`.
- `sleep_switch: save_battery` lets a switch of the device decide if it sleeps. While the switch is off, the device stays awake and listens. When it changes, the device restarts. `relay_switch` does the same for a [relay](relay.md#set-it-up).
- An entity in `sensors`, `binary_sensors` or `text_sensors` with `optional: true`, such as `- {id: pressure, optional: true}`, reaches Home Assistant only after its first value. So one firmware fits boards with different sensors. The device remembers what it has found until you pair it again.
- `flash_lights: true` lets an automation in Home Assistant [flash a light](types.md#flash).
- The device sends the warnings and errors of its log to Home Assistant, where [the page of the device](home-assistant.md#warnings) lists them. So you see without a cable that a sensor doesn't answer. Each line takes up to 120 bytes of a packet that the device sends anyway. A device that sleeps sends one more packet in a wake with a new line. `send_warnings: false` turns it off.
- `live_log: true` gives a device that is always on the switch **Live log**. While it is on, the device sends every line that ESPHome's `logger` writes, and [the device's page](home-assistant.md#log) shows them as they arrive. So you can read the log of a device in a wall or on a roof. From version 0.41.0, what ESPHome hides in its log, such as the name of the Wi-Fi network, is left out. The device sends up to four packets a second for it, and it turns the switch off after 10 minutes. A device with `deep_sleep` has no live log, unless it has a `sleep_switch`.
- To reach a bridge that is far away, [use a relay](relay.md). `long_range: true` lets the device use the ESP32's [Long Range mode](range.md#long-range-mode).
- To let the device sleep between its reports, see [Run on a battery](battery.md).
