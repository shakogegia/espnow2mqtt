# Let a device run actions and read states

A device can also decide itself what happens. It asks to run an action, such as `light.toggle` on `light.desk`, or to read the state of an entity. The first time, the ESP-NOW page and a notification ask if you allow it. Nothing happens until you do.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-permission-dark.webp">
  <img width="420" src="./images/page-permission-light.webp" alt="The page asks if the desk panel may read light.desk and sun.sun, with a button to allow each and one to refuse it.">
</picture>

- For an action, your answer counts only for that device, that action and that entity. You can change it on the device's page.
- For a state, it counts only for that device and that entity or attribute. The state goes to the MQTT broker, and the bridge passes it on only to the devices that you allowed it for. This needs a bridge and an integration that are up to date. With an older one, each of your paired devices gets the state if it asks for it.
- If something else pairs under the address of a device, its answers are gone, and Home Assistant asks again.
- An action that you allow runs the next time the device asks for it.
- For an action without an entity, such as `script.good_night`, the device chooses the details. Allow only actions that can do no harm with any details. Details that name entities, devices or areas are refused.
- **Forget device** removes the answers too.

Think twice about locks, alarms and garage doors. A stolen device could use them.

[`state-display.yaml`](../examples/esphome/state-display.yaml) is a display that shows two states. An action is [`espnow2mqtt_device.call`](esphome.md#options) in ESPHome, and the [Arduino examples](arduino.md#try-the-examples) have both.

## Toggle a light with a button {#toggle-a-light}

In ESPHome, this button toggles a light each time you press it. It is wired between the pin and GND:

```yaml
binary_sensor:
  - platform: gpio
    id: wall_button
    pin:
      number: GPIO4
      inverted: true
      mode: INPUT_PULLUP
    on_press:
      - espnow2mqtt_device.call:
          action: light.toggle
          entity_id: light.desk
```

- **`light.toggle`** is an action that Home Assistant has built in. It turns a light off if it is on, and on if it is off. Others are `light.turn_on`, `switch.toggle`, `cover.open_cover` and `scene.turn_on`. To see all of them, open **Developer tools > Actions** in Home Assistant, and switch to YAML mode there for the exact name.
- **`light.desk`** stands for your own light. To find its name, open **Developer tools > States** and search for it. It works for every light in Home Assistant, and not only for ESP-NOW devices.
- **For several things at once**, make a script or a scene in Home Assistant, and let the button run it with `script.turn_on` or `scene.turn_on`, and the script or the scene as the `entity_id`. Then you change what the button does in Home Assistant, without new firmware.

Press the button once, and allow it on the **ESP-NOW** page. From the next press on, it works. One button can also do [different things for a single, a double and a long press](button-automation.md#double).

## Read a state {#read-a-state}

In ESPHome, a sensor with the platform `espnow2mqtt_device` has the state of an entity in Home Assistant. It is what the platform `homeassistant` is for a device on Wi-Fi, and it takes the same options:

```yaml
sensor:
  - platform: espnow2mqtt_device
    id: outside
    entity_id: sensor.outdoor_temperature

binary_sensor:
  - platform: espnow2mqtt_device
    id: front_door
    entity_id: binary_sensor.front_door

text_sensor:
  - platform: espnow2mqtt_device
    id: heating
    entity_id: climate.hall
    attribute: hvac_action   # optional: an attribute in place of the state
```

- Use it like any other sensor: in a display, in a lambda as `id(outside).state`, or with `on_value`.
- While Home Assistant has no value, such as for `unavailable` or before you allow it, a sensor has no number, a binary sensor has no state, and a text sensor says `unknown`.
- A binary sensor is on for `on`, and for an attribute that is `true`.
- A device that is always on gets a change at once. One that sleeps gets the states each time it wakes.
- The sensor stays on the device. With a `name` and `internal: false`, it is also an entity of this device in Home Assistant.
- The device names every state that it reads in one packet. That is enough for about 8 of them, and ESPHome says so if yours don't fit.

To only start actions when a state changes, use `watch`. The automation gets the state as the text `x`:

```yaml
espnow2mqtt_device:
  watch:
    - entity_id: light.desk
      attribute: brightness   # optional
      on_value:
        - logger.log:
            format: "The brightness is %s"
            args: [x.c_str()]
```

## Control an entity {#control-an-entity}

A switch, a number, a select, a button or a text with the platform `espnow2mqtt_device` controls an entity in Home Assistant. A touch display or a rotary knob then uses it like one of its own:

```yaml
switch:
  - platform: espnow2mqtt_device
    id: desk_light
    entity_id: light.desk

number:
  - platform: espnow2mqtt_device
    id: wanted_temperature
    entity_id: input_number.wanted_temperature

select:
  - platform: espnow2mqtt_device
    id: house_mode
    entity_id: input_select.house_mode
    options: [Day, Night, Away]

button:
  - platform: espnow2mqtt_device
    id: movie
    entity_id: scene.movie
```

| | It controls | With the action |
|---|---|---|
| `switch` | A light, a switch, a fan, a siren, a humidifier, a remote, a group, an `input_boolean`, an automation or a script | `homeassistant.turn_on` and `homeassistant.turn_off` |
| `number` | A `number` or an `input_number` | `set_value` |
| `select` | A `select` or an `input_select` | `select_option` |
| `button` | A `button`, an `input_button`, a scene or a script | `press` or `turn_on` |
| `text` | A `text` or an `input_text`, with up to about 150 letters | `set_value` |

- The first time, Home Assistant asks if the device may read the entity, and if it may run each action on it. A switch has two actions, so it asks for both.
- The entity shows what Home Assistant says. So a switch turns on when the light is on, a moment after you ask, and it stays off if Home Assistant refuses.
- A number takes any value unless you give it a `min_value`, a `max_value` and a `step`. Home Assistant knows the real range and refuses what is outside of it.
- A select needs its `options` here, the same ones that it has in Home Assistant.
- For everything else, such as a brightness or a blind, use the action [`espnow2mqtt_device.call`](esphome.md#options).
- A device that sleeps sends the action when it wakes, and sees the new state the next time.

## Fire an event {#fire-an-event}

On Wi-Fi, `homeassistant.event` fires an event that automations start from. Through the bridge, `espnow2mqtt_device.event` does the same, so those automations stay as they are:

```yaml
binary_sensor:
  - platform: gpio
    pin: GPIO9
    id: doorbell
    on_press:
      - espnow2mqtt_device.event:
          event: esphome.doorbell
          data:
            door: front
```

- The name starts with `esphome.`, and has small letters, digits and `_` after it.
- The first time, Home Assistant asks if the device may fire this event. Nothing happens until you allow it, and what the device asked for before is not made up for.
- `data` takes fixed values and lambdas, up to 200 bytes as JSON. It also takes [templates](#templates).
- The event also has the `device_id` of the device, as on Wi-Fi.
- It needs the ESP-NOW integration with version 0.36.0 or newer. Any bridge that passes on actions can do it. The blueprint below fires no events.
- For a new device, an [`event` entity](button-automation.md) is the better choice. It needs no permission and works without the integration.

In Arduino, it is a call with `homeassistant.event` as the action and the name of the event in place of the entity:

```cpp
device.call({.action = "homeassistant.event", .entity_id = "esphome.doorbell", .data = R"({"door":"front"})"});
```

## Let Home Assistant fill in a template {#templates}

On Wi-Fi, an action or an event can have a template that Home Assistant fills in, with `data_template` and `variables`. Through the bridge, `espnow2mqtt_device.call` and `espnow2mqtt_device.event` take both in the same way:

```yaml
binary_sensor:
  - platform: gpio
    pin: GPIO9
    id: air_button
    on_press:
      - espnow2mqtt_device.call:
          action: notify.phone
          data:
            title: Air
          data_template:
            message: "It is {{ humidity | round(1) }} % in the hall"
          variables:
            humidity: return id(humidity).state;
```

- A variable is a lambda, as on Wi-Fi. A number stays a number, so a template can calculate with it.
- A template can use the variables, calculate with numbers, choose with `if`, and use what changes a text or a number, such as `round`, `int`, `upper`, `replace` or `now()`.
- A template can't read states, because a device reads only [what you allowed](#read-a-state). Read the state on the device and hand it over as a variable.
- From version 0.41.0, a template can't have a loop, `set`, a macro or an import either. The integration of the versions 0.37.0 to 0.40.0 let templates do more than this page said, so update it if you allowed actions to a device.
- A template can't say what the action is for, also not inside a list or an object. `entity_id` has its own line, and it takes a lambda.
- The templates and the variables count toward the 200 bytes of the data.
- If a template fails, the action doesn't run, and the page of the device says that it failed. The log of Home Assistant has the reason.
- It needs the ESP-NOW integration with version 0.37.0 or newer, and any bridge that passes on actions can do it. The blueprint below fills in no templates.
- For a new device, a lambda under `data` does the same without a template.

## Actions and states without the integration {#without-the-integration}

The rest of this page is only for you if you don't use the ESP-NOW integration. Then a blueprint, which is a ready-made automation, runs the actions, and a few lines of YAML share the states.

### Run actions with the blueprint

1. [Import the blueprint](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fgithub.com%2Fshakogegia%2Fespnow2mqtt%2Fblob%2Fmain%2Fhome-assistant%2Fblueprints%2Fautomation%2Fespnow2mqtt%2Fdevice_actions.yaml) into Home Assistant.
2. Create one automation from the blueprint for each device.
3. Enter the device's MAC address as 12 lowercase hex digits, such as `246f28a1b2c3`. **Last pairing result** on the bridge's page shows it in this form after you pair the device.
4. List the allowed actions and pick the allowed entities.
5. For an action without an entity, such as `script.good_night`, use the second list, **Allowed actions without an entity**. The device chooses the details here too, so list only actions that can do no harm.

If you also have the integration, the automation decides for that device, and the ESP-NOW page doesn't ask.

If you imported the blueprint before this list existed, import it again.

The automation refuses everything that isn't listed.

### Share states with mqtt_statestream

Devices read states that Home Assistant's `mqtt_statestream` integration publishes. Add this to `configuration.yaml` and restart Home Assistant. List only the entities that devices need.

```yaml
mqtt_statestream:
  base_topic: statestream
  publish_attributes: true
  include:
    entities:
      - light.desk
```

- The base topic must be `statestream`.
- Each of your paired devices can read all of these entities, also if you have the integration.
- `publish_attributes` is only needed for paths such as `light.desk#brightness`.
- Home Assistant publishes an entity when its state changes, not when it starts. A device gets no value for an entity that hasn't changed since you added this.
