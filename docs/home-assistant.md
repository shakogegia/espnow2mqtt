# Actions and states

You need the MQTT integration, connected to the same broker as the bridge. The bridge and its devices then appear by themselves. The two steps below are optional.

## Let devices run actions

1. [Import the blueprint](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fgithub.com%2Fshakogegia%2Fespnow2mqtt%2Fblob%2Fmain%2Fhome-assistant%2Fblueprints%2Fautomation%2Fespnow2mqtt%2Fdevice_actions.yaml) into Home Assistant.
2. Create one automation from the blueprint for each device.
3. Enter the device's MAC address as 12 lowercase hex digits, such as `246f28a1b2c3`. **Last pairing result** on the bridge's page shows it in this form after you pair the device.
4. List the allowed actions and pick the allowed entities.

The automation refuses everything that isn't listed. Leave out locks, alarms and garage doors. A stolen device could use them.

## Let devices read states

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
