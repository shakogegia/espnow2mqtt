# Make a device

You build a device from an ESP32 with Wi-Fi or an [ESP8266](#esp8266), and whatever you connect to it. It never joins your Wi-Fi.

1. **Pick what it does** in the table below.
2. **Write its firmware** in one of two ways:
   - [ESPHome](#esphome) if you don't want to program. It works with everything that ESPHome has a component for.
   - [Arduino](arduino.md) if you write your own code, or if a battery has to last long. It starts faster than ESPHome.
3. **[Pair it](pairing.md)** with the bridge.

Do you only need a temperature, a humidity or a door contact? [Install a sensor](sensor.md) from the browser, without a config.

Whatever you give the device shows up in Home Assistant by itself. This is a panel with a switch, a number, a list and a button:

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-device-dark.webp">
  <img width="420" src="./images/page-device-light.webp" alt="The values and controls of the panel: LED on, brightness 60, mode comfort, and a restart button.">
</picture>

## What a device can be

A device can be almost anything that you can wire to a board and that ESPHome or an Arduino library supports. The table shows how it appears in Home Assistant. A device can have any mix of these, and each example is a complete ESPHome config to start from.

| Device | In Home Assistant | ESPHome list | Example |
|---|---|---|---|
| Temperature, humidity and any other measurement | Sensor | `sensors` | [`climate-sensor.yaml`](../examples/esphome/climate-sensor.yaml) on a battery, [`sensor.yaml`](../examples/esphome/sensor.yaml) |
| Soil moisture sensor for a plant | Sensor | `sensors` | [`soil-moisture.yaml`](../examples/esphome/soil-moisture.yaml), on a battery |
| Motion sensor | Binary sensor | `binary_sensors` | [`motion.yaml`](../examples/esphome/motion.yaml), on a battery |
| Door or window contact | Binary sensor | `binary_sensors` | [`battery.yaml`](../examples/esphome/battery.yaml), on a battery |
| Water leak sensor | Binary sensor | `binary_sensors` | [`leak.yaml`](../examples/esphome/leak.yaml), on a battery |
| Button or remote control | Event, to [start an automation](actions.md#button) | `events` | [`button.yaml`](../examples/esphome/button.yaml) on a battery, and [`remote`](../examples/remote/src/main.cpp) in Arduino, with four buttons |
| Tag reader for NFC and RFID cards | On the **Tags** page of Home Assistant | [an action](#tags) | [`tag-reader.yaml`](../examples/esphome/tag-reader.yaml) |
| Relay, plug | Switch | `switches` | [`sensor.yaml`](../examples/esphome/sensor.yaml) |
| Light, LED strip | Light with brightness, color, white, effects and transitions | `lights` | [`light.yaml`](../examples/esphome/light.yaml) |
| Blind, curtain, garage door | Cover with position and tilt | `covers` | [`cover.yaml`](../examples/esphome/cover.yaml) |
| Water or gas valve | Valve with position | `valves` | |
| Siren, buzzer, chime | Siren with tones, volume and duration | [`sirens`](#sirens) | [`siren.yaml`](../examples/esphome/siren.yaml) |
| Humidifier, dehumidifier | Humidifier with a target humidity and modes | [`humidifiers`](#humidifiers) | [`humidifier.yaml`](../examples/esphome/humidifier.yaml) |
| Door lock, electric strike | Lock | `locks` | [`lock.yaml`](../examples/esphome/lock.yaml) |
| Robot vacuum | Vacuum with its state and fan speeds | [`vacuums`](#robots) | [`vacuum.yaml`](../examples/esphome/vacuum.yaml) |
| Robot lawn mower | Lawn mower with its state | [`lawn_mowers`](#robots) | [`lawn-mower.yaml`](../examples/esphome/lawn-mower.yaml) |
| Camera for single pictures, such as of a water meter | Image, the last picture with its time | [`cameras`](#cameras) | [`camera.yaml`](../examples/esphome/camera.yaml) |
| Fan | Fan with speed, oscillation, direction and presets | `fans` | [`fan.yaml`](../examples/esphome/fan.yaml) |
| Thermostat, air conditioner | Climate with modes, target temperatures, target humidity, fan, swing and presets | `climates` | [`thermostat.yaml`](../examples/esphome/thermostat.yaml) |
| Water heater, boiler | Water heater with modes, target temperature and the current one | `water_heaters` | [`water-heater.yaml`](../examples/esphome/water-heater.yaml) |
| Setting, text to show, action | Number, select, text, button | `numbers`, `selects`, `texts`, `buttons` | [`sensor.yaml`](../examples/esphome/sensor.yaml) |
| Alarm clock, timer | Date, time, or both | [`datetimes`](#dates-and-times) | [`timer.yaml`](../examples/esphome/timer.yaml) |
| Infrared remote for a television, an air conditioner or a fan | Infrared, which Home Assistant's integrations for these brands use | [`infrared`](#infrared) | [`infrared.yaml`](../examples/esphome/infrared.yaml) |
| Alarm system | Alarm panel with a keypad for the code | [`alarm_control_panels`](#alarm-panels) | [`alarm-panel.yaml`](../examples/esphome/alarm-panel.yaml) |
| Display or speaker for messages | Notify, which the action `notify.send_message` writes to | [`messages`](#messages) | [`message-display.yaml`](../examples/esphome/message-display.yaml) |
| Tag for keys, a bag or a car | Device tracker, home or away | [`presence`](#presence) | [`presence.yaml`](../examples/esphome/presence.yaml), on a battery |
| Any text that the device reports | Sensor | `text_sensors` | |
| Display with a temperature or a door from Home Assistant | Nothing, it [only reads](actions.md#let-devices-run-actions-and-read-states) | `watch` | [`state-display.yaml`](../examples/esphome/state-display.yaml) |

Not every light, blind or thermostat can do everything in the table. Home Assistant shows only what the device says it can do.

Lights, covers, valves, locks, fans, thermostats, texts, tag readers, sirens, humidifiers, water heaters, dates, times, infrared, alarm panels, messages, presence, robots and cameras need a bridge with the same version as the device, or a newer one. An older bridge pairs such a device but can't show its entities, and **Last pairing result** says so. Update the bridge first.

A light, a blind, a lock, a siren, a robot, an alarm panel or an infrared remote should listen all the time, so give it mains power. On a battery, it would do what you ask only when it next wakes.

## ESPHome

[Install with ESPHome](install.md#_2-add-a-first-device) has a complete config to start from, and you can paste the examples above into ESPHome as they are.

Write a normal ESPHome config without `wifi`, `api`, `ota` and `mqtt`, and add `espnow2mqtt_device:`. Everything in it that has a name shows up in Home Assistant, with its name, unit and icon. You can turn a device that you already have into an ESP-NOW device in this way.

To choose what Home Assistant sees, list the entities by their `id`. Then the others stay on the device. This is also where the options go:

```yaml
espnow2mqtt_device:
  pairing_code: !secret pairing_code   # optional, 16 random characters or more
  expire_after: 30min                  # optional
  sensors: [temperature]
  switches: [relay]
  watch:
    - entity_id: light.desk
      on_value:
        - logger.log: "The light has changed"
```

- The table above has all the lists. A device can have 64 entities, and each thing that a light, a cover, a fan, a siren, a robot, a humidifier, a water heater or a thermostat can do counts as one more.
- A few details of ESPHome don't reach Home Assistant: the separate brightness of a color and of a white light that are on together, the away mode and the two targets of a water heater, and everything after the first 63 bytes of a text.
- The action `espnow2mqtt_device.call` runs a Home Assistant action, and `espnow2mqtt_device.pair` starts pairing.
- `sleep_when_delivered: true` goes to deep sleep as soon as every sensor has a value and everything is delivered. It needs ESPHome's `deep_sleep` with a `run_duration`.
- `sleep_switch: save_battery` lets a switch of the device decide if it sleeps. While the switch is off, the device stays awake and listens. When it changes, the device restarts.
- An entity in `sensors`, `binary_sensors` or `text_sensors` with `optional: true`, such as `- {id: pressure, optional: true}`, reaches Home Assistant only after its first value. So one firmware fits boards with different sensors. The device remembers what it has found until you pair it again.
- To reach a bridge that is far away, [use a relay](range.md).
- There is no `ota`. New firmware comes over USB, or [from the ESP-NOW page](updates.md) if you add `updates`.

### Alarm panels

An alarm panel is an `alarm_control_panel` in ESPHome, such as the one of the platform `template`:

```yaml
espnow2mqtt_device:
  alarm_control_panels: [house_alarm]
```

- The device itself watches its sensors and sounds the siren, so it also does that while Home Assistant or the bridge is off.
- The device checks the code. Home Assistant asks for one and passes on what somebody typed, but doesn't know the right one. What they typed goes through your MQTT server as plain text, and over the air it is encrypted.
- The device drops an action that reaches it more than a minute late.
- Give an alarm a [pairing code](pairing.md), so that nobody else can pair with it after **Forget device**.

In Arduino, add an entity of the kind `EntityKind::AlarmPanel`. Its `options` say what it can do, such as `arm_home`, `arm_away`, `trigger` and `code`. Its handler gets the action and the code with `parse_alarm_command(text)`, and must check the code. Report the state with `device.set(alarm, AlarmState::ArmedAway)`.

### Cameras

An `esp32_camera` can send single pictures, but no video. Give it a name, and say when it sends one:

```yaml
esp32_camera:
  id: picture
  name: Picture
  resolution: 640x480
  jpeg_quality: 15        # a higher number makes a smaller picture
  idle_framerate: 0 fps   # no pictures that nobody asked for
  # and the pins of your board

interval:
  - interval: 1h
    then:
      - espnow2mqtt_device.send_picture: picture

espnow2mqtt_device:
  cameras: [picture]
```

- You need the [integration](home-assistant.md) of this project in Home Assistant. It puts the pieces of a picture together. Without it, the image stays unknown.
- A picture has at most 64 KB. One with 640x480 has about 20 to 60 KB. If yours is too large, the log of the device says so.
- One of 20 KB is about 100 packets, and one of 60 KB is about 300. Other values and commands of the device go first.
- If a piece gets lost for good, Home Assistant keeps the last picture. The device doesn't keep a picture for later, so while the bridge or MQTT is away, it is lost.
- After a restart of Home Assistant, the image is unknown until the next picture.
- To ask for a picture from Home Assistant, add a button that runs the action. The [example](../examples/esphome/camera.yaml) has one, and switches on a lamp for the picture.
- A [relay](range.md) needs the same version as the device, or a newer one.

In Arduino, add an entity of the kind `EntityKind::Picture`, and send the JPEG file with `send_picture`. It stays in memory until it has left. With the `esp32-camera` library:

```cpp
camera = device.add({.kind = EntityKind::Picture, .key = "picture", .name = "Picture"});

camera_fb_t* fb = esp_camera_fb_get();
if (fb) {
  std::shared_ptr<const uint8_t> jpeg(fb->buf, [fb](const uint8_t*) { esp_camera_fb_return(fb); });
  device.send_picture(camera, jpeg, fb->len);
}
```

### Dates and times

`datetimes` takes ESPHome's [`datetime`](https://esphome.io/components/datetime/) entities, which are a date, a time, or both. A device can also get the time from the bridge, so `on_time` works without Wi-Fi and without a clock chip:

```yaml
time:
  - platform: espnow2mqtt_device

espnow2mqtt_device:
  datetimes: [start]

datetime:
  - platform: template
    id: start
    name: Start
    type: time
    optimistic: true
    on_time: [switch.turn_on: pump]
```

- The device asks for the time about once a minute, and each time that it wakes. In between, and while the bridge is away, its clock goes on by itself. After a power loss it has no time until the bridge answers.
- ESPHome takes the time zone from the computer that builds the firmware. For another one, set `timezone`.
- The bridge gets the time from the [integration](home-assistant.md). Without it, let an automation publish `{{ now().timestamp() | int }}` to `espnow2mqtt/bridge/set/time` every minute, with the name of your bridge.
- In Arduino, `device.watch("bridge.time", …)` gives the seconds since 1970 in UTC. The kinds are `EntityKind::Date`, `EntityKind::Time` and `EntityKind::DateTime`, and their values are texts such as `2026-12-25`, `07:30:00` and, in UTC, `2026-12-25T07:30:00Z`.

### Humidifiers

ESPHome has no humidifiers, so you name the entities that make one:

```yaml
espnow2mqtt_device:
  humidifiers:
    - id: humidifier
      name: Humidifier
      switch: active           # turns it on and off
      target_humidity: wanted  # a number
      humidity: humidity       # a sensor. Optional, like the two below
      mode: fan_level          # a select
      running: relay_on        # a binary sensor: whether it works right now
```

- Your config decides when it runs, so it still works while Home Assistant is away. The [example](../examples/esphome/humidifier.yaml) shows how.
- `device_class: dehumidifier` makes it a dehumidifier.
- `icon` and `key` work as for other entities. Leave out the `name` of the parts that shouldn't also show up on their own.

### Infrared

An infrared LED or an infrared receiver is a `remote_transmitter` or a `remote_receiver` in ESPHome. Name it here, and Home Assistant can use it:

```yaml
espnow2mqtt_device:
  infrared:
    - id: remote_control
      name: Infrared
      transmitter: infrared_led
    - id: remote_sensor
      name: Infrared receiver
      receiver: infrared_receiver
```

- You need no codes. Add the integration for your brand in Home Assistant, such as **LG Infrared**, and choose this device in it. Home Assistant [lists them all](https://www.home-assistant.io/integrations/infrared/).
- Signals go out one after the other, in the order in which Home Assistant sent them. One that can't go out within a minute is dropped.
- The device itself can still use both, such as with `on_nec`.
- `icon` and `key` work as for other entities.

In Arduino, add an entity of the kind `EntityKind::InfraredEmitter`. Its handler gets what to send with `signal_of(value)`: a frequency, and times in microseconds that are negative while the light is off. For an `EntityKind::InfraredReceiver`, call `device.hear(receiver, signal)`.

### Messages

A device can get messages for people, to show them on a display or to say them:

```yaml
espnow2mqtt_device:
  messages:
    - id: messages
      name: Messages
      on_message:
        - logger.log: {format: "%s", args: [x.c_str()]}
```

An automation sends one with the action `notify.send_message`:

```yaml
action: notify.send_message
target: {entity_id: notify.hall_messages}
data: {message: The washing machine is done}
```

- The device gets the message as `x`. Up to 20 short messages wait for it, in the order in which Home Assistant sent them. After that, a new one replaces the oldest.
- A message can have 1980 bytes, which is about as many letters. The rest of a longer one is left out, and so is the `title`.
- A battery device gets its messages when it next wakes, unless they waited for longer than an hour or its expiry time.
- `icon` and `key` work as for other entities.

A `texts` entity is better for a text that stays, because Home Assistant shows what is in it.

In Arduino, add an entity of the kind `EntityKind::Notify`. Its handler gets the text.

### Presence

The bridge can say if a device is near it. Put the device on your keys or in your car, and Home Assistant shows it as home or away:

```yaml
espnow2mqtt_device:
  presence:
    - id: keys
      name: Keys
      away_after: 10min   # from 10s to 7 days
```

- The device is home from the first packet that the bridge gets, and away when the bridge has heard nothing from it for `away_after`. A device on a battery should wake at least two or three times in that time, because a packet can get lost.
- To see it as a person, open **Settings**, **People** in Home Assistant and choose the device under the person.
- While the bridge or Home Assistant is off, nobody leaves. A bridge that starts again listens for the whole time before it says that somebody is away.
- A device that reaches the bridge through a [relay](range.md#use-a-relay) is home, too.
- A device can have one of these, along with any other entities.

In Arduino, add an entity of the kind `EntityKind::Presence`, with the seconds as the `max` of its `range`.

### Robots

ESPHome has no robot vacuums and lawn mowers, so you say how one does its tasks, and what it does now:

```yaml
espnow2mqtt_device:
  vacuums:
    - id: robot
      name: Robot
      start_action: [button.press: clean]
      pause_action: [button.press: pause]
      dock_action: [button.press: home]
  lawn_mowers:
    - id: mower
      name: Mower
      start_action: [button.press: mow]
      dock_action: [button.press: go_home]

binary_sensor:
  - platform: gpio
    pin: GPIO4
    id: on_the_dock
    trigger_on_initial_state: true
    on_press:
      - espnow2mqtt_device.vacuum_state: {id: robot, state: docked}
    on_release:
      - espnow2mqtt_device.vacuum_state: {id: robot, state: cleaning}
```

- The actions for both are `start_action`, `pause_action`, `stop_action` and `dock_action`. A vacuum also has `clean_spot_action` and `locate_action`. One is enough, and Home Assistant offers only those that you give.
- Home Assistant shows what the robot does, not what somebody asked for. So use the actions `espnow2mqtt_device.vacuum_state` and `espnow2mqtt_device.lawn_mower_state` when that changes. The state is `cleaning` or `mowing`, `docked`, `paused`, `idle`, `returning` or `error`. In a lambda, use `id(robot).set_state("docked");`.
- `fan_speeds: [Quiet, Turbo]` lets Home Assistant choose how strong the vacuum sucks. The `fan_speed_action` gets the speed as `x`. If the robot changes it by itself, use `espnow2mqtt_device.vacuum_state` with a `fan_speed`.
- A new task stops the action of the last one, also if that still waits in a `delay`.
- A command that reaches the robot more than a minute late is dropped, so no blade starts when nobody expects it. Keep all of the mower's own safety, such as its stop button.
- There are no maps and no rooms.
- `icon` and `key` work as for other entities.

In Arduino, add an entity of the kind `EntityKind::Vacuum` or `EntityKind::LawnMower`, and list what it can do in the options of its attribute `Attr::Task`. A command has the index of one of them:

```cpp
mower = device.add({.kind = EntityKind::LawnMower, .key = "mower", .name = "Mower",
                    .attributes = {{Attr::Task, {"start", "dock"}}}},
                   [](const Value& value) {
                     const auto task = std::get<Attributes>(value).get(Attr::Task);
                     if (task == 0) start_mowing();
                     if (task == 1) drive_home();
                   });
device.set(mower, Attributes{{Attr::Action, RobotState::Docked}});  // when it is on its dock
```

### Sirens

ESPHome has no sirens, so you say what one does when it goes on and off. This one switches a relay:

```yaml
espnow2mqtt_device:
  sirens:
    - id: siren
      name: Siren
      turn_on_action: [switch.turn_on: relay]
      turn_off_action: [switch.turn_off: relay]
```

- Home Assistant can turn it on for a number of seconds. The device itself then turns it off.
- `tones: [Doorbell, Alarm]` lets Home Assistant choose one of them, and `volume: true` lets it set the volume. The `turn_on_action` gets them as `tone` and as `volume` from 0 to 1.
- The actions `espnow2mqtt_device.siren_on` and `espnow2mqtt_device.siren_off` turn it on and off on the device, such as at the end of a tune.
- `icon` and `key` work as for other entities.

A button can also [ring it without Home Assistant](actions.md#without-home-assistant).

### Tags

A reader such as the PN532, the RC522 or the RDM6300 has `on_tag` in ESPHome. Give it the action `espnow2mqtt_device.tag_scanned`:

```yaml
pn532_i2c:
  on_tag:
    - espnow2mqtt_device.tag_scanned: !lambda return x;
```

Home Assistant lists each tag that it has seen under **Settings**, **Tags**. There you can give a tag a name, and an automation can start from it. A tag has no entity, because it has no state.

In Arduino, add an entity of the kind `EntityKind::Tag`, and call `device.scan(reader, id)` for each tag.

Many cards and stickers can be copied, so think twice before you let one open a door.

## ESP8266

Read about [its limits](boards.md#esp8266) first, above all for a battery.

| | Mains power | Battery |
|---|---|---|
| ESPHome | [`esp8266.yaml`](../examples/esphome/esp8266.yaml) | [`esp8266-battery.yaml`](../examples/esphome/esp8266-battery.yaml) |
| Arduino | [`mains`](../examples/mains/src/main.cpp) and [`light`](../examples/light/src/main.cpp) with `-e d1_mini`, `nodemcuv2` or `esp01_1m` | [`battery-esp8266`](../examples/battery-esp8266/src/main.cpp) with `-e d1_mini` or `nodemcuv2` |

In Arduino, use `Esp8266Device`, or `EspDevice` for a sketch that runs on both chips. A sketch can't use the EEPROM library at the same time.

If the board was the [test device](flash.md#test-device) or the [ready sensor](sensor.md) before, press **Forget device** on its page before you install your own firmware. Most boards then keep their key in another place, so the new firmware doesn't find it, and the bridge refuses to pair a device that it still has.

## How a battery device works

1. A timer or a pin wakes it.
2. It sends its new values. The bridge answers and passes them on to Home Assistant.
3. If a command is waiting, the device gets it now.
4. It sleeps again.

If no answer comes, it sends again, and then looks for the bridge on other Wi-Fi channels.

### Show how full the battery is {#battery-level}

The **ESP-NOW** page shows the level of every battery and warns below 15%. For that, a device needs a sensor with the device class `battery`.

Many boards have no way to measure their battery. Then connect two equal resistors, such as 220 kΩ each, in a row between the battery's plus and GND, and connect the point between them to an analog pin. The pin then gets half of the voltage, which it can take. A capacitor of 100 nF between that pin and GND makes the value steadier. On an ESP32 use one of the pins 32 to 39, because the others don't work together with the radio. [Pins](boards.md#pins) has them for the other chips.

This is for a lithium battery of 3.7 V. Add it to your ESPHome config, and add `battery` to `sensors` of `espnow2mqtt_device`:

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

## Good to know {#rules-for-both}

- **Keys.** The key identifies an entity in Home Assistant. In ESPHome it is the entity's `id`, unless you set `key`. An entity without an `id` gets a key from its name, so a new name makes a new entity. With an `id`, a new `name` keeps the entity. A new key makes a new one.
- **Pairing.** A new device looks for a bridge by itself. Also give every device a way to [pair again](pairing.md#pair-a-device-again), such as a button that calls `espnow2mqtt_device.pair` in ESPHome or `device.pair()` in Arduino. The examples use the BOOT or FLASH button.
- **Commands.** After a command, the device reports the state that the entity really has. A sleeping device gets its commands when it next wakes. A command that waits longer than the expiry time, or 1 hour without one, is dropped. For a lock, a garage door, a gate, a siren, a robot or an alarm panel, and for every device that is always on, it is dropped after a minute. Settings, which are entities with the category `config`, wait for as long as it takes.
- **Power loss.** A power loss can drop an event or a command, but never repeats one.
- **Unavailable.** A device that is always on becomes unavailable in Home Assistant when the bridge has heard nothing from it for 5 minutes. One that sleeps needs an expiry time for that. Without one it stays available, because a door contact can be silent for months. A button keeps showing its last press.
- **Expiry.** With an expiry time, a device that sleeps and its sensors become unavailable when reports stop. Set it to at least two or three times the report interval. A device that is always on repeats the state of a binary sensor and a text sensor by itself, because those often stay the same for days. It doesn't repeat a number, so a broken sensor still shows up.
