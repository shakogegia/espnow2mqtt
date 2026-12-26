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

This needs no permission, because Home Assistant decides what happens. If the light is an ESP-NOW device too, it also works [without Home Assistant](direct-control.md).
