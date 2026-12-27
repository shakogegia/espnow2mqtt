"""The first config of a new device in ESPHome, which has all that the bridge needs."""

import json
from typing import Final

ESP8266: Final = "esp8266"
# The chips that ESPHome can put on ESP-NOW, and the pin of the BOOT button on most of their boards
BOOT_PINS: Final = {
    "esp32": 0,
    "esp32s2": 0,
    "esp32s3": 0,
    "esp32c2": 9,
    "esp32c3": 9,
    "esp32c5": 28,
    "esp32c6": 9,
    "esp32c61": 9,
    ESP8266: 0,
}
MAX_HOST_NAME: Final = 31  # what ESPHome allows

ESP32_CHIP = """\
esp32:
  variant: {chip}
  framework:
    type: esp-idf
"""
ESP8266_CHIP = """\
esp8266:
  board: nodemcuv2  # also fits a D1 mini
"""
UPDATES = """\
  updates:  # installs new versions without a cable
    public_key: {key}
"""
CONFIG = """\
esphome:
  name: {name}
  friendly_name: {title}

{chip}
logger:

external_components:
  - source: github://shakogegia/espnow2mqtt@main
    refresh: 0s
    components: [espnow2mqtt_device]

espnow2mqtt_device:
{updates}
# Hold the BOOT button for 3 seconds to pair the device again
binary_sensor:
  - platform: gpio
    id: boot
    pin:
      number: GPIO{boot}
      inverted: true
      mode: INPUT_PULLUP
{warning}    on_click:
      min_length: 3s
      max_length: 60s
      then:
        - espnow2mqtt_device.pair:

# Everything with a name shows up in Home Assistant. Add your own parts here:
# https://esphome.io/components/
sensor:
{sensor}"""
NO_WARNING = """\
      ignore_strapping_warning: true
"""
TEMPERATURE = """\
  - platform: internal_temperature
    name: Chip temperature
"""
# An ESP8266 can't measure its temperature
UPTIME = """\
  - platform: uptime
    name: Uptime
"""


def starter_yaml(name: str, title: str, chip: str, key: str | None) -> str:
    """Return the config. The name is the one of its file, and the title is for people."""
    is_esp8266 = chip == ESP8266
    return CONFIG.format(
        name=name,
        # JSON is YAML too, and quotes what a title can have in it
        title=json.dumps(title, ensure_ascii=False),
        chip=ESP8266_CHIP if is_esp8266 else ESP32_CHIP.format(chip=chip),
        # An ESP8266 can't go back to its old firmware, so its owner has to decide that
        updates=UPDATES.format(key=json.dumps(key)) if key and not is_esp8266 else "",
        boot=BOOT_PINS[chip],
        warning="" if is_esp8266 else NO_WARNING,
        sensor=UPTIME if is_esp8266 else TEMPERATURE,
    )
