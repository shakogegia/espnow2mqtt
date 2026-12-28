# Examples

These show how to connect different things to the bridge. Copy one, or take the part that you need for your own device. They are only a start: anything that ESPHome or an Arduino library supports can connect.

- **ESPHome, the short way:** the **ESP-NOW** page [makes a new device](esphome.md#first-device) from most of these examples, with your name and chip already in it.
- **ESPHome, by hand:** in ESPHome, select **Create device**, **Advanced set up options** and **Empty Configuration**, and replace what is there with the file. Set the chip of your board and the pins at the places that the file names. [Connect an ESPHome device](esphome.md) has the steps.
- **Arduino:** the examples are in the menu of the Arduino IDE, and [work with PlatformIO](arduino.md#try-the-examples) too.

Then [pair the device](pairing.md). [Device types](types.md) lists everything that Home Assistant can show.

## Without a config {#browser}

These two install from your browser, to try the bridge quickly:

- **[Test device](test-device.md):** needs only a board. It has a measurement, a switch and a button.
- **[Ready-made sensor](sensor.md):** for temperature, light, motion or a door. It finds the sensor that you connected.

## Measure

| What you connect | Power | Example |
|---|---|---|
| Temperature and humidity | Battery | [ESPHome](../examples/esphome/climate-sensor.yaml), [Arduino](../examples/climate/src/main.cpp) |
| The moisture of a plant's soil | Battery | [ESPHome](../examples/esphome/soil-moisture.yaml) |
| The electricity that your home uses, from the light on the meter | Mains | [ESPHome](../examples/esphome/pulse-meter.yaml) |
| How full a tank is | Mains | [ESPHome](../examples/esphome/tank-level.yaml) |
| A picture every hour, such as of a water meter | Mains | [ESPHome](../examples/esphome/camera.yaml) |

## Notice something

| What you connect | Power | Example |
|---|---|---|
| A door or a window | Battery | [ESPHome](../examples/esphome/battery.yaml), [Arduino](../examples/battery/src/main.cpp) |
| Motion | Battery | [ESPHome](../examples/esphome/motion.yaml) |
| Somebody in a room, also if they sit still | Mains | [ESPHome](../examples/esphome/room-presence.yaml) |
| A water leak | Battery | [ESPHome](../examples/esphome/leak.yaml) |
| Your keys, your bag or your car at home | Battery | [ESPHome](../examples/esphome/presence.yaml) |
| An NFC or RFID card at the door | Mains | [ESPHome](../examples/esphome/tag-reader.yaml) |

## Press a button

| What you connect | Power | Example |
|---|---|---|
| One button, for a light or a doorbell | Battery | [ESPHome](../examples/esphome/button.yaml) |
| One button, with a single, a double and a long press | Mains | [ESPHome](button-automation.md#double) |
| A remote control with four buttons | Battery | [Arduino](../examples/remote/src/main.cpp) |
| An infrared remote for the television or the air conditioner | Mains | [ESPHome](../examples/esphome/infrared.yaml) |
| A radio remote for sockets, blinds or a cooker hood on 433 MHz | Mains | [ESPHome](../examples/esphome/radio.yaml) |

## Switch and move things

| What you connect | Power | Example |
|---|---|---|
| A light, such as an LED strip | Mains | [ESPHome](../examples/esphome/light.yaml), [Arduino](../examples/light/src/main.cpp) |
| A roller blind | Mains | [ESPHome](../examples/esphome/cover.yaml) |
| A garage door with an opener | Mains | [ESPHome](../examples/esphome/garage-door.yaml) |
| A door with an electric strike | Mains | [ESPHome](../examples/esphome/lock.yaml) |
| A pump or a feeder that starts at a set time | Mains | [ESPHome](../examples/esphome/timer.yaml) |
| A robot vacuum | Mains | [ESPHome](../examples/esphome/vacuum.yaml) |
| A robot lawn mower | Mains | [ESPHome](../examples/esphome/lawn-mower.yaml) |

## Heat, cool and dry

| What you connect | Power | Example |
|---|---|---|
| A thermostat | Mains | [ESPHome](../examples/esphome/thermostat.yaml) |
| A fan | Mains | [ESPHome](../examples/esphome/fan.yaml) |
| A humidifier or dehumidifier | Mains | [ESPHome](../examples/esphome/humidifier.yaml) |
| A water heater | Mains | [ESPHome](../examples/esphome/water-heater.yaml) |

## Show and warn

| What you connect | Power | Example |
|---|---|---|
| A display with values from Home Assistant | Mains | [ESPHome](../examples/esphome/state-display.yaml) |
| A display for messages | Mains | [ESPHome](../examples/esphome/message-display.yaml) |
| A siren or a chime | Mains | [ESPHome](../examples/esphome/siren.yaml) |
| An alarm panel | Mains | [ESPHome](../examples/esphome/alarm-panel.yaml) |

## A bit of everything

| What you connect | Power | Example |
|---|---|---|
| A sensor, a switch, a number, a button and an action | Mains | [ESPHome](../examples/esphome/sensor.yaml), [Arduino](../examples/mains/src/main.cpp) |
| The test device that the browser installs | Mains | [ESPHome](../examples/esphome/test-device.yaml) |

## On an ESP8266 {#esp8266}

Read about [its limits](boards.md#esp8266) first, above all for a battery.

| | Mains power | Battery |
|---|---|---|
| ESPHome | [`esp8266.yaml`](../examples/esphome/esp8266.yaml) | [`esp8266-battery.yaml`](../examples/esphome/esp8266-battery.yaml) |
| Arduino | [`mains`](../examples/mains/src/main.cpp) and [`light`](../examples/light/src/main.cpp) with `-e d1_mini`, `nodemcuv2` or `esp01_1m` | [`battery-esp8266`](../examples/battery-esp8266/src/main.cpp) with `-e d1_mini` or `nodemcuv2` |

In Arduino, use `Esp8266Device`, or `EspDevice` for a sketch that runs on both chips. A sketch can't use the EEPROM library at the same time.

If the board was the test device or the ready-made sensor before, press **Forget device** on its page before you install your own firmware. Most boards then keep their key in another place, so the new firmware doesn't find it, and the bridge refuses to pair a device that it still has.
