# Device types

This is what a device can be, how it appears in Home Assistant, and the name of its list under `espnow2mqtt_device` in [ESPHome](esphome.md#options). To start from a complete config, see [Examples](examples.md).

| Device | In Home Assistant | In ESPHome |
|---|---|---|
| Temperature, humidity and any other measurement | Sensor | `sensors` |
| Soil moisture sensor for a plant | Sensor | `sensors` |
| Motion sensor | Binary sensor | `binary_sensors` |
| Door or window contact | Binary sensor | `binary_sensors` |
| Water leak sensor | Binary sensor | `binary_sensors` |
| Button or remote control | Event, to [start an automation](button-automation.md) | `events` |
| Tag reader for NFC and RFID cards | On the **Tags** page of Home Assistant | [an action](#tags) |
| Relay, plug | Switch | `switches` |
| Light, LED strip | Light with brightness, color, white, effects and transitions | `lights` |
| Blind, curtain, garage door | Cover with position and tilt | `covers` |
| Water or gas valve | Valve with position | `valves` |
| Siren, buzzer, chime | Siren with tones, volume and duration | [`sirens`](#sirens) |
| Humidifier, dehumidifier | Humidifier with a target humidity and modes | [`humidifiers`](#humidifiers) |
| Door lock, electric strike | Lock | `locks` |
| Robot vacuum | Vacuum with its state and fan speeds | [`vacuums`](#robots) |
| Robot lawn mower | Lawn mower with its state | [`lawn_mowers`](#robots) |
| Camera for single pictures, such as of a water meter | Image, the last picture with its time | [`cameras`](#cameras) |
| Fan | Fan with speed, oscillation, direction and presets | `fans` |
| Thermostat, air conditioner | Climate with modes, target temperatures, target humidity, fan, swing and presets | `climates` |
| Water heater, boiler | Water heater with modes, target temperature and the current one | `water_heaters` |
| Setting, text to show, action | Number, select, text, button | `numbers`, `selects`, `texts`, `buttons` |
| Alarm clock, timer | Date, time, or both | [`datetimes`](#dates-and-times) |
| Infrared remote for a television, an air conditioner or a fan | Infrared, which Home Assistant's integrations for these brands use | [`infrared`](#infrared) |
| Radio remote for sockets, blinds or a cooker hood on 433 MHz | Radio frequency, which Home Assistant's integrations for these brands use | [`radio_frequencies`](#radio) |
| Alarm system | Alarm panel with a keypad for the code | [`alarm_control_panels`](#alarm-panels) |
| Display or speaker for messages | Notify, which the action `notify.send_message` writes to | [`messages`](#messages) |
| Something to run with several values, such as a text and for how long to show it | Nothing, an automation [gives it the values](#actions) | [`actions`](#actions) |
| Tag for keys, a bag or a car | Device tracker, home or away | [`presence`](#presence) |
| Any text that the device reports | Sensor | `text_sensors` |
| Display with a temperature or a door from Home Assistant | Nothing, it [only reads](device-actions.md#read-a-state) | `platform: espnow2mqtt_device` of a sensor, or `watch` |

Not every light, blind or thermostat can do everything in the table. Home Assistant shows only what the device says it can do.

Lights, covers, valves, locks, fans, thermostats, texts, tag readers, sirens, humidifiers, water heaters, dates, times, infrared, radios, alarm panels, messages, presence, robots, cameras and actions need a bridge with the same version as the device, or a newer one. An older bridge pairs such a device but can't show its entities, and **Last pairing result** says so. Update the bridge first.

A light, a blind, a lock, a siren, a robot, an alarm panel, an infrared remote or a radio should listen all the time, so give it mains power. On a battery, it would do what you ask only when it next wakes.

## How Home Assistant shows them {#hints}

These settings of ESPHome's entities work, too:

| Setting | In Home Assistant |
|---|---|
| `disabled_by_default: true` of any entity | The entity is off until you enable it |
| `mode: password` of a `text` | Dots instead of the text |
| `mode: box` or `mode: slider` of a `number` | A field to type in, or a slider |
| `assumed_state: true` of a `switch` | One button for on and one for off, because the device can't know if the switch is on |

- They need a bridge with version 0.34.0 or newer. One with 0.32.0 or 0.33.0 shows the entity without them, and **an older one refuses the whole device**. So update the bridge first.
- `disabled_by_default` counts only when Home Assistant sees the entity for the first time.
- `mode: password` hides the text only on the screen. Everyone who can read your MQTT broker can still read it, and so can Home Assistant's automations and its history.

In Arduino, add `.hints` to the entity, such as `.hints = kHintPassword`. The others are `kHintDisabled`, `kHintBox`, `kHintSlider` and `kHintAssumed`.

## Let a light flash {#flash}

An automation can let a light flash, such as when somebody is at the door. The light then goes back to what it did before:

```yaml
action: light.turn_on
target:
  entity_id: light.hall
data:
  flash: short
  rgb_color: [255, 0, 0]
```

`short` takes 2 seconds, and `long` takes 10. For this, add a line to the device:

```yaml
espnow2mqtt_device:
  flash_lights: true
```

**Update the bridge first**, because one before 0.32.0 refuses the whole device then. It needs 0.35.0 for the flash. Without the line, the light turns on and stays on.

In Arduino, add `.hints = kHintFlash` to the light. Your code gets the seconds as `Attr::Flash`, and has to go back by itself.

## Alarm panels

An alarm panel is an `alarm_control_panel` in ESPHome, such as the one of the platform `template`:

```yaml
espnow2mqtt_device:
  alarm_control_panels: [house_alarm]
```

- The device itself watches its sensors and sounds the siren, so it also does that while Home Assistant or the bridge is off.
- The device checks the code. Home Assistant asks for one and passes on what somebody typed, but doesn't know the right one. What they typed goes through your MQTT broker as plain text, and over the air it is encrypted.
- The device drops an action that reaches it more than a minute late.
- Give an alarm a [pairing code](pairing.md#code), so that nobody else can pair with it while it is new or after **Forget device**. ESPHome warns if it has none.

In Arduino, add an entity of the kind `EntityKind::AlarmPanel`. Its `options` say what it can do, such as `arm_home`, `arm_away`, `trigger` and `code`. Its handler gets the action and the code with `parse_alarm_command(text)`, and must check the code. Report the state with `device.set(alarm, AlarmState::ArmedAway)`.

## Cameras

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

- You need the [integration](integration.md) of this project in Home Assistant. It puts the pieces of a picture together. Without it, the image stays unknown.
- A picture has at most 64 KB. One with 640x480 has about 20 to 60 KB. If yours is too large, the log of the device says so.
- One of 20 KB is about 100 packets, and one of 60 KB is about 300. Other values and commands of the device go first.
- If a piece gets lost for good, Home Assistant keeps the last picture. The device doesn't keep a picture for later, so while the bridge or MQTT is away, it is lost.
- After a restart of Home Assistant, the image is unknown until the next picture.
- To ask for a picture from Home Assistant, add a button that runs the action. The [example](../examples/esphome/camera.yaml) has one, and switches on a lamp for the picture.
- A [relay](relay.md) needs the same version as the device, or a newer one.

In Arduino, add an entity of the kind `EntityKind::Picture`, and send the JPEG file with `send_picture`. It stays in memory until it has left. With the `esp32-camera` library:

```cpp
camera = device.add({.kind = EntityKind::Picture, .key = "picture", .name = "Picture"});

camera_fb_t* fb = esp_camera_fb_get();
if (fb) {
  std::shared_ptr<const uint8_t> jpeg(fb->buf, [fb](const uint8_t*) { esp_camera_fb_return(fb); });
  device.send_picture(camera, jpeg, fb->len);
}
```

## Dates and times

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
- The bridge gets the time from the [integration](integration.md). Without it, let an automation publish `{{ now().timestamp() | int }}` to `espnow2mqtt/bridge/set/time` every minute, with the name of your bridge.
- In Arduino, `device.watch("bridge.time", …)` gives the seconds since 1970 in UTC. The kinds are `EntityKind::Date`, `EntityKind::Time` and `EntityKind::DateTime`, and their values are texts such as `2026-12-25`, `07:30:00` and, in UTC, `2026-12-25T07:30:00Z`.

## Humidifiers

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

## Infrared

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
- ESPHome's own `infrared` entity, with the platform `ir_rf_proxy`, works too. Without lists it goes to Home Assistant like everything that has a name. With lists, name its transmitter or receiver here. One with a `frequency` is a radio. ESPHome now has [`radio_frequency`](#radio) for that.
- `icon` and `key` work as for other entities.

In Arduino, add an entity of the kind `EntityKind::InfraredEmitter`. Its handler gets what to send with `signal_of(value)`: a frequency, and times in microseconds that are negative while the light is off. For an `EntityKind::InfraredReceiver`, call `device.hear(receiver, signal)`.

## Radio

A transmitter or a receiver for 433 MHz works in the same way, for remotes that send with radio waves. In ESPHome, it is a [`radio_frequency`](https://esphome.io/components/radio_frequency/) entity:

```yaml
espnow2mqtt_device:
  radio_frequencies: [radio]

radio_frequency:
  - platform: ir_rf_proxy
    id: radio
    name: Radio
    frequency: 433.92MHz
    remote_transmitter_id: radio_module

remote_transmitter:
  - id: radio_module
    pin: GPIO4
    carrier_duty_percent: 100%
```

- Home Assistant gets it from the [ESP-NOW integration](integration.md), because MQTT has no radios. It is still on the page of its device. Update the integration together with the bridge.
- You need no codes. Add the integration for your brand in Home Assistant, such as **KlikAanKlikUit**, and choose this device in it. Home Assistant [lists them all](https://www.home-assistant.io/integrations/radio_frequency/).
- For a receiver, use `remote_receiver_id` with a `remote_receiver`. Home Assistant 2026.10 only has transmitters, so a receiver needs a newer one.
- A receiver hears noise all the time, so the device sends only signals with at least 16 times. A button that somebody holds gives one signal, not one for each repeat.
- Without `frequency`, Home Assistant may send on any frequency. That fits a module that can change it, such as a CC1101.
- It works only with remotes that turn the radio wave on and off, which are most of the cheap ones. ESPHome calls it OOK or ASK.
- ESPHome says that `radio_frequency` is experimental, so a new version of ESPHome can change it.

The [example](../examples/esphome/radio.yaml) has two simple modules, one to send and one to receive.

A CC1101 does both, and gets the frequency from Home Assistant. It has to know when to send and when to receive:

```yaml
espnow2mqtt_device:
  radio_frequencies: [radio, radio_receiver]

spi:
  clk_pin: GPIO18
  mosi_pin: GPIO23
  miso_pin: GPIO19

cc1101:
  id: radio_chip
  cs_pin: GPIO5
  frequency: 433.92MHz

remote_transmitter:
  - id: radio_sender
    pin: GPIO32  # GDO0 of the CC1101
    carrier_duty_percent: 100%
    on_transmit:
      - cc1101.begin_tx: radio_chip
    on_complete:
      - cc1101.set_frequency: 433.92MHz  # to receive again
      - cc1101.begin_rx: radio_chip

remote_receiver:
  - id: radio_ear
    pin: GPIO33  # GDO2 of the CC1101
    filter: 50us
    idle: 4ms

radio_frequency:
  - platform: ir_rf_proxy
    id: radio
    name: Radio
    remote_transmitter_id: radio_sender
    on_control:
      - cc1101.set_frequency:
          id: radio_chip
          value: !lambda return x.get_frequency().value_or(433920000);
  - platform: ir_rf_proxy
    id: radio_receiver
    name: Radio receiver
    remote_receiver_id: radio_ear
```

In Arduino, add an entity of the kind `EntityKind::RadioTransmitter`. Its handler gets what to send with `radio_signal_of(value)`: a frequency in Hz, how many times to send it, and times in microseconds that are negative while the radio is silent. For an `EntityKind::RadioReceiver`, call `device.hear_radio(receiver, signal)`. The `range` of both says which frequencies they can use, in kHz. Leave it out if they can use any.

## Messages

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

## Actions with values {#actions}

A device can run something with several values that belong together, such as a text and for how long to show it. It works like an action under `api:` on Wi-Fi, so those lines only move here:

```yaml
espnow2mqtt_device:
  actions:
    - action: show
      variables:
        line: string
        seconds: int
      then:
        - lambda: id(screen).show(line, seconds);
```

With the [integration](integration.md), Home Assistant gets an action for it, named after the device. The editor of an automation shows a field for each value:

```yaml
action: espnow2mqtt.hall_display_show
data:
  line: The washing machine is done
  seconds: 30
```

Without the integration, an automation gives it the values over MQTT. The topic has the address of the device, which its page in Home Assistant shows, and the name of the action:

```yaml
action: mqtt.publish
data:
  topic: espnow2mqtt/246f28a1b2c3/set/show
  payload: '{"line": "The washing machine is done", "seconds": 30}'
```

- A variable is a `bool`, an `int`, a `float` or a `string`. A list can't come through the bridge.
- The action runs only when every variable has a value of its type, and nothing else is in the payload. The bridge refuses anything else and writes that to its log. The action of the integration says what is wrong right away.
- If you rename the device in Home Assistant, the action of the integration gets the new name, so change the automations that use it.
- Each one runs, in the order in which they came. A battery device gets them when it next wakes, unless they waited for longer than an hour or its expiry time.
- All values together can have 1980 bytes. A letter outside of English can take 2 to 4 of them.
- The name has small letters, digits and `_`, and no entity can have it as its key. Home Assistant shows no entity for an action, and it counts as one of the 64 that a device can have.
- The bridge needs version 0.35.0 or newer.

For a single value, a `numbers`, `texts` or `buttons` entity is easier, because Home Assistant shows it.

In Arduino, add an entity of the kind `EntityKind::Action`, with its values in `options`, such as `line:string`. Its handler gets the JSON, and `parse_action_values()` reads it.

## Presence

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
- A device that reaches the bridge through a [relay](relay.md) is home, too.
- A device can have one of these, along with any other entities.

In Arduino, add an entity of the kind `EntityKind::Presence`, with the seconds as the `max` of its `range`.

## Robots

ESPHome has no robot vacuums and lawn mowers, so you say how one does its tasks, and what it does now:

```yaml
espnow2mqtt_device:
  vacuums:
    - id: robot
      name: Robot
      start_action: [button.press: clean]
      pause_action: [button.press: wait]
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

## Sirens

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

A button can also [ring it without Home Assistant](direct-control.md).

## Tags

A reader such as the PN532, the RC522 or the RDM6300 has `on_tag` in ESPHome. Give it the action `espnow2mqtt_device.tag_scanned`:

```yaml
pn532_i2c:
  on_tag:
    - espnow2mqtt_device.tag_scanned: !lambda return x;
```

Home Assistant lists each tag that it has seen under **Settings**, **Tags**. There you can give a tag a name, and an automation can start from it. A tag has no entity, because it has no state.

In Arduino, add an entity of the kind `EntityKind::Tag`, and call `device.scan(reader, id)` for each tag.

Many cards and stickers can be copied, so think twice before you let one open a door.
