# Start an automation with a button

A button shows up in Home Assistant as an event. It has no on and off, only the last press. Use it like this:

1. Open **Settings > Automations & scenes** and create an automation.
2. Under **When**, add the trigger **Event received**. Choose the button's entity, and the kinds of press that count, such as `press`.
3. Under **Then do**, choose what happens.
4. Save it, and press the button to try it.

This is the same as YAML, for an automation that you write yourself. Replace both entities with yours:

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

`light.toggle` is an action of Home Assistant, and `light.desk` stands for your own light. [Where to find both](device-actions.md#toggle-a-light).

This needs no permission, because Home Assistant decides what happens. If the light is an ESP-NOW device too, it also works [without Home Assistant](direct-control.md).

## Single, double and long press {#double}

One button can do several things. In ESPHome, `on_multi_click` tells the presses apart, and the event says which one it was:

```yaml
espnow2mqtt_device:
  events: [wall_button]

event:
  - platform: template
    id: wall_button
    name: Button
    device_class: button
    event_types: [press, double, long]

binary_sensor:
  - platform: gpio
    id: wall_button_pin
    pin:
      number: GPIO4
      inverted: true
      mode: INPUT_PULLUP
    filters:
      - delayed_on_off: 10ms   # a button bounces for a moment
    on_multi_click:
      - invalid_cooldown: 10ms
        timing:
          - ON for at most 700ms
          - OFF for at least 350ms
        then:
          - event.trigger: {id: wall_button, event_type: press}
      - invalid_cooldown: 10ms
        timing:
          - ON for at most 700ms
          - OFF for at most 350ms
          - ON for at most 700ms
        then:
          - event.trigger: {id: wall_button, event_type: double}
      - invalid_cooldown: 10ms
        timing:
          - ON for at least 700ms
        then:
          - event.trigger: {id: wall_button, event_type: long}
```

Make one automation for each kind, with `double` or `long` in place of `press`. In [direct control](direct-control.md), you choose the kind under what has to happen.

- With `invalid_cooldown`, the button is ready for the next press at once. Without it, a press right after another one can get lost.
- A single press works a third of a second later than without this, because the device first waits for a second one. If that is too slow, make both `350ms` shorter. A double press then has to be faster too.
- This is for a device that is always on, also an ESP8266. **A button on a battery sleeps.** Its first press wakes it, and it is not ready in time for a second one. So give each thing its own button there, as in the [remote control with four buttons](../examples/remote/src/main.cpp).
- Without an automation, the device can [run the actions itself](device-actions.md#toggle-a-light): put `espnow2mqtt_device.call` in place of `event.trigger`.
