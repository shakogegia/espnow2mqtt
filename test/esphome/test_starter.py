"""The config that the ESP-NOW page makes in ESPHome for a new device. Compiles nothing.

Run it with ESPHome's Python: `make test-yaml`.
"""

from concurrent.futures import ThreadPoolExecutor
from importlib import util
import unittest

from test_device_yaml import GITHUB, PUBLIC_KEY, ROOT, esphome

# Not as a part of the integration, which needs Home Assistant
spec = util.spec_from_file_location("starter", ROOT / "custom_components/espnow2mqtt/starter.py")
starter = util.module_from_spec(spec)
spec.loader.exec_module(starter)

TITLE = 'The "best": Küche #1'


class Starter(unittest.TestCase):
    def test_esphome_accepts_it_for_every_chip(self):
        def run(case: tuple[str, str | None]) -> tuple[int, str, str]:
            text = starter.starter_yaml("my-sensor", TITLE, *case)
            self.assertIn(GITHUB, text)
            return esphome(["compile", "--only-generate"], text.replace(GITHUB, str(ROOT / "components")))

        cases = [(chip, key) for chip in starter.BOOT_PINS for key in (None, PUBLIC_KEY)]
        with ThreadPoolExecutor() as pool:
            results = dict(zip(cases, pool.map(run, cases)))
        for (chip, key), (code, output, generated) in results.items():
            with self.subTest(chip=chip, key=key):
                self.assertEqual(code, 0, output[-1000:])
                self.assertIn("Küche #1", generated)
                # The first value in Home Assistant
                self.assertIn("Uptime" if chip == "esp8266" else "Chip temperature", generated)
                self.assertEqual("set_updates" in generated, bool(key) and chip != "esp8266")


if __name__ == "__main__":
    unittest.main()
