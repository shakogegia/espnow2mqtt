# Make a device with ESPHome

You list what the board has in a config, which is a text file in the YAML format, and ESPHome builds the firmware from it. If ESPHome [has a component](https://esphome.io/components/) for your part, it can be a device.

You need a [bridge](bridges.md) that works, a board with a USB cable, and ESPHome 2026.12 or later, for example as the Home Assistant app.

## A first device {#first-device}

1. In ESPHome, create a new device and replace its config with this. Set `variant` to [the chip of your board](boards.md), in lowercase and without the dash, such as `esp32s3`.

   ```yaml
   esphome:
     name: my-sensor
     friendly_name: My sensor

   esp32:
     variant: esp32
     framework:
       type: esp-idf

   external_components:
     - source: github://shakogegia/espnow2mqtt@main
       refresh: 0s
       components: [espnow2mqtt_device]

   logger:

   espnow2mqtt_device:

   sensor:
     - platform: internal_temperature
       name: Chip temperature
   ```

2. Connect the board over USB and choose **Install**.
3. In Home Assistant, select **Pair new device** on the **ESP-NOW** page. You have 2 minutes.
4. Hold the device within about a meter of the bridge, and wait a few seconds.

**My sensor** appears in Home Assistant with its temperature. Everything that you add with a `name` shows up there too. If it doesn't, see [A device doesn't pair](pairing.md#a-device-doesn-t-pair).

ESPHome shows this device as offline. That is normal, because it has no Wi-Fi. You update it over USB, or [over ESP-NOW](updates.md) once you set that up.

This device is the shortest one possible, so it has no way to [pair again](pairing.md#pair-a-device-again), for example with another bridge. The [examples](examples.md) use the BOOT button of the board for that. Start from one of them for a device that you want to keep.

## Your own config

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

[Device types](types.md) has all the lists.

- A device can have 64 entities, and each thing that a light, a cover, a fan, a siren, a robot, a humidifier, a water heater or a thermostat can do counts as one more.
- A few details of ESPHome don't reach Home Assistant: the separate brightness of a color and of a white light that are on together, the away mode and the two targets of a water heater, and everything after the first 63 bytes of a text.
- The action `espnow2mqtt_device.call` runs a Home Assistant action, and `espnow2mqtt_device.pair` starts pairing.
- `sleep_when_delivered: true` goes to deep sleep as soon as every sensor has a value and everything is delivered. It needs ESPHome's `deep_sleep` with a `run_duration`.
- `sleep_switch: save_battery` lets a switch of the device decide if it sleeps. While the switch is off, the device stays awake and listens. When it changes, the device restarts. `relay_switch` does the same for a [relay](relay.md#own).
- An entity in `sensors`, `binary_sensors` or `text_sensors` with `optional: true`, such as `- {id: pressure, optional: true}`, reaches Home Assistant only after its first value. So one firmware fits boards with different sensors. The device remembers what it has found until you pair it again.
- To reach a bridge that is far away, [use a relay](relay.md).
- There is no `ota`. New firmware comes over USB, or [over ESP-NOW](updates.md) if you add `updates`.
