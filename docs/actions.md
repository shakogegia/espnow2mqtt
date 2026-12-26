# Actions and states

A device can control your home, not only report to it. A button on a battery can turn on a lamp of another brand, and a small display can show if a door is open.

## Start an automation with a button {#button}

A button shows up in Home Assistant as an event. It has no on and off, only the last press. Use it like this:

1. Open **Settings > Automations & scenes** and create an automation.
2. Under **When**, add the trigger **Event received**. Choose the button's entity, and the kinds of press that count, such as `press`.
3. Under **Then do**, choose what happens.

In YAML:

```yaml
triggers:
  - trigger: event.received
    target:
      entity_id: event.esp_now_button_button
    options:
      event_type: [press]
actions:
  - action: light.toggle
    target:
      entity_id: light.desk
```

This needs no permission, because Home Assistant decides what happens. If the light is an ESP-NOW device too, it also works [without Home Assistant](#without-home-assistant).

## Let a device decide {#let-devices-run-actions-and-read-states}

A device can also decide itself what happens. It asks to run an action, such as `light.toggle` on `light.desk`, or to read the state of an entity. The first time, the ESP-NOW page and a notification ask if you allow it. Nothing happens until you do.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./images/page-permission-dark.webp">
  <img width="420" src="./images/page-permission-light.webp" alt="The page asks if the desk panel may read light.desk and sun.sun, with a button to allow each and one to refuse it.">
</picture>

- For an action, your answer counts only for that device, that action and that entity. You can change it on the device's page.
- A state that you share goes to the MQTT server. From then on, your other paired devices can read it too if they ask for it.
- If something else pairs under the address of a device, its answers are gone, and Home Assistant asks again.
- An action that you allow runs the next time the device asks for it.
- For an action without an entity, such as `script.good_night`, the device chooses the details. Allow only actions that can do no harm with any details. Details that name entities, devices or areas are refused.
- **Forget device** removes the answers too.

Think twice about locks, alarms and garage doors. A stolen device could use them.

[`state-display.yaml`](../examples/esphome/state-display.yaml) is a display that shows two states. How a device asks is in [Make a device](esphome.md#your-own-config), and in the [Arduino examples](arduino.md#try-the-examples).

## Control a light without Home Assistant {#without-home-assistant}

A button or a sensor can control a light, a fan or a blind directly. A press of a button normally goes through the bridge and the MQTT server to Home Assistant, which then tells the light what to do. If both are ESP-NOW devices, the bridge can do that by itself. Then the button also works while Home Assistant restarts, and while the MQTT server is off.

1. Open the button or the light on the **ESP-NOW** page.
2. Under **Direct control**, select **Add**.
3. Choose what has to happen, what it controls, and what it does.
4. Under **And then**, choose if it ends by itself.

| When this happens | Do this | And then |
|---|---|---|
| A button is pressed | Toggle the light | |
| A button is pressed | Turn the light on | Turn it off after 5 minutes |
| A button is held | Make the light brighter | |
| A motion sensor detects something | Turn the light on | Turn it off 5 minutes after the motion ends |
| The humidity goes above 60 % | Turn the fan on | Turn it off when the humidity is below 57 % |
| The light level goes above 20000 lx | Close the blind | Open it when the level is below 15000 lx |

It can toggle a light, a switch, a fan, a humidifier or a siren or turn it on or off, and open, close or stop a blind. A light with a brightness can turn on at the one that you choose, and a press can make it brighter or darker by a fifth.

For more than one light, select **Control one more**. Each gets an entry of its own. For anything with conditions, such as only at night, make an automation.

### How it ends

- Every new press or motion starts the time again.
- If the light was on already, it stays on. It also stays on if you, an automation or another button turn it on in the meantime.
- If two motion sensors turn on the same light, it goes off after the last of them.
- If the sensor falls silent, that counts as the end. So a fan stops if the battery of its sensor is empty.
- If the bridge restarts in the meantime, it still turns the light off.

A measurement starts something once, when it passes the limit. It has to pass the second limit before it can start it again, so a value that goes up and down a little switches nothing all the time.

### Good to know

- If an automation already does the same, turn it off. Otherwise both act, and a light that toggles twice stays as it was.
- Both devices have to be paired with the same bridge. It runs up to 64 of these. Only the bridge needs an update for this, not the devices.
- What you control should be always on. A device that sleeps does it only if it wakes up within a minute.
- Locks, valves, and covers that are a door, a garage door or a gate can't be controlled this way, and neither can settings.
- If something else pairs under the address of the button, it gets nothing of this. If you forget the button and pair it again, the page asks if it is still the same device. Select **Use again**, and everything is as before.
- If you [replace the bridge](bridge.md#replace-a-broken-bridge), the new one goes on with all of this.
- After a restart, the bridge doesn't know if a light is on, so the first press turns it on. The first value of a sensor starts only what also ends by itself.
- The bridge still needs its Wi-Fi. If the router is off, nothing works.

Home Assistant still gets every press, so you can use the same button in automations for other things.

## Actions and states without the integration {#without-the-integration}

You can run actions and share states with a blueprint and some YAML.

### Run actions with the blueprint

1. [Import the blueprint](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fgithub.com%2Fshakogegia%2Fespnow2mqtt%2Fblob%2Fmain%2Fhome-assistant%2Fblueprints%2Fautomation%2Fespnow2mqtt%2Fdevice_actions.yaml) into Home Assistant.
2. Create one automation from the blueprint for each device.
3. Enter the device's MAC address as 12 lowercase hex digits, such as `246f28a1b2c3`. **Last pairing result** on the bridge's page shows it in this form after you pair the device.
4. List the allowed actions and pick the allowed entities.
5. For an action without an entity, such as `script.good_night`, use the second list, **Allowed actions without an entity**. The device chooses the data for it, so list only actions that can do no harm with any data. Data that names entities, devices or areas is refused.

If you also have the integration, the automation decides for that device, and the ESP-NOW page doesn't ask.

If you imported the blueprint before this list existed, import it again.

The automation refuses everything that isn't listed. Leave out locks, alarms and garage doors. A stolen device could use them.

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
- `publish_attributes` is only needed for paths such as `light.desk#brightness`.
- Home Assistant publishes an entity when its state changes, not when it starts. A device gets no value for an entity that hasn't changed since you added this.
