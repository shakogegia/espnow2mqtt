"""The configs in the guides for things that a device can be and do. Compiles nothing.

Run it with ESPHome's Python: `make test-yaml`.
"""

from concurrent.futures import ThreadPoolExecutor
import re
import unittest

from test_device_yaml import ROOT, esphome

GUIDES = ("battery", "boards", "button-automation", "device-actions", "relay", "types")

# What the configs use, but leave to the reader
REST = f"""
esphome: {{name: guide}}
esp32: {{variant: esp32, framework: {{type: esp-idf}}}}
logger:
external_components:
  - source: {{type: local, path: {ROOT / "components"}}}
    components: [espnow2mqtt_device]
packages:
  rest:
    i2c: {{id: wires, sda: GPIO26, scl: GPIO27}}
    psram:
    remote_transmitter: {{id: infrared_led, pin: GPIO16, carrier_duty_percent: 50%}}
    remote_receiver: {{id: infrared_receiver, pin: GPIO17}}
    globals:
      - {{id: screen, type: int}}
    alarm_control_panel:
      - {{platform: template, id: house_alarm, codes: ["1234"]}}
    output:
      - {{platform: ledc, id: lamp, pin: GPIO13}}
    light:
      - {{platform: monochromatic, id: ceiling, output: lamp}}
    switch:
      - {{platform: template, id: pump, optimistic: true}}
      - {{platform: template, id: active, optimistic: true}}
      - {{platform: template, id: relay, optimistic: true}}
    number:
      - {{platform: template, id: wanted, optimistic: true, min_value: 30, max_value: 80, step: 1}}
    sensor:
      - {{platform: template, id: humidity}}
    select:
      - {{platform: template, id: fan_level, optimistic: true, options: [Low, High]}}
    binary_sensor:
      - {{platform: template, id: relay_on}}
    button:
      - {{platform: template, id: clean}}
      - {{platform: template, id: wait}}
      - {{platform: template, id: home}}
      - {{platform: template, id: mow}}
      - {{platform: template, id: go_home}}
"""

CAMERA_PINS = """  external_clock: {pin: GPIO0, frequency: 20MHz}
  i2c_id: wires
  data_pins: [GPIO5, GPIO18, GPIO19, GPIO21, GPIO36, GPIO39, GPIO34, GPIO35]
  vsync_pin: GPIO25
  href_pin: GPIO23
  pixel_clock_pin: GPIO22"""


def configs() -> list[tuple[str, str]]:
    """Each config with its place. The rest is for Home Assistant."""
    found = []
    for guide in GUIDES:
        text = (ROOT / f"docs/{guide}.md").read_text()
        for block in re.finditer(r"^```yaml\n(.*?)^```", text, re.DOTALL | re.MULTILINE):
            config = block[1].replace("  # and the pins of your board", CAMERA_PINS)
            if re.match(r"action:|triggers:|mqtt_statestream:", config):
                continue
            if not re.search(r"^espnow2mqtt_device:", config, re.MULTILINE):
                config += "\nespnow2mqtt_device:\n"
            found.append((f"{guide}.md:{text.count(chr(10), 0, block.start()) + 1}", config))
    return found


class Guides(unittest.TestCase):
    def test_esphome_accepts_the_configs(self):
        found = configs()
        self.assertGreater(len(found), 15)

        def run(config: str) -> tuple[int, str, str]:
            return esphome(["compile", "--only-generate"], REST + config)

        with ThreadPoolExecutor() as pool:
            results = pool.map(run, [config for _, config in found])
        for (place, _), (code, output, _) in zip(found, results):
            with self.subTest(place):
                self.assertEqual(code, 0, output.split("Failed config")[-1][:1000])


if __name__ == "__main__":
    unittest.main()
