"""The first config of a new device in ESPHome, which has all that the bridge needs."""

import json
import re
import textwrap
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
    "esp32s31": 61,
    ESP8266: 0,
}
NO_EXAMPLES: Final = (ESP8266, "esp32s31")  # their pins are too different
NO_RMT: Final = ("esp32c2", "esp32c61")  # what an infrared LED otherwise uses
MAX_HOST_NAME: Final = 31  # what ESPHome allows
# The files in examples/esphome of the repo that a new device can start from. The others need more
# than pins, such as a certain board or a secret.
EXAMPLES: Final = (
    *("climate-sensor", "soil-moisture", "pulse-meter", "tank-level"),
    *("battery", "motion", "room-presence", "leak", "tag-reader", "presence"),
    *("button", "infrared", "radio"),
    *("light", "cover", "timer"),
    *("thermostat", "water-heater", "fan", "humidifier"),
    *("state-display", "message-display", "alarm-panel", "siren"),
)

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
  - source: github://shakogegia/espnow2mqtt@stable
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


def example_yaml(text: str, name: str, title: str, chip: str, key: str | None) -> str:
    """Return an example of the repo as the config of a new device. Raises ValueError."""
    head, start, body = text.partition("\n\n")
    text = _without_first_steps(head) + start + body
    changes = {
        r"^  variant: .*$": f"  variant: {chip}",
        r"^  name: .*$": f"  name: {name}",
        r"^  friendly_name: .*$": f"  friendly_name: {json.dumps(title, ensure_ascii=False)}",
    }
    if chip in NO_RMT:
        text = re.sub(r"^ *non_blocking: true.*\n", "", text, flags=re.MULTILINE)
    if key:
        updates = UPDATES.format(key=json.dumps(key))
        changes[r"^espnow2mqtt_device:\n"] = f"espnow2mqtt_device:\n{updates}"
    for old, new in changes.items():
        # A function, because a title can have a backslash. The first name is the one of ESPHome.
        text, count = re.subn(old, lambda _, new=new: new, text, count=1, flags=re.MULTILINE)
        if not count:
            raise ValueError(f"The example has no {old}")
    return text


def _without_first_steps(comment: str) -> str:
    """Leave out what is done already: to copy the file, and to set the chip."""
    paragraphs = comment.replace("\n#\n", "\n\n").split("\n\n")
    kept = []
    for paragraph in paragraphs:
        words = " ".join(line.removeprefix("#").strip() for line in paragraph.splitlines())
        rest = re.sub(r"(Then you|You) can paste this file into ESPHome as it is\. ?", "", words)
        rest = re.sub(r"Set the chip of your board(,| and) ", "Set ", rest)
        rest = re.sub(r"Set the chip of your board( below)?\. ?", "", rest).strip()
        if rest == words:
            kept.append(paragraph)
        elif rest:
            kept.append(textwrap.fill(rest, 80, initial_indent="# ", subsequent_indent="# "))
    return "\n#\n".join(kept)
