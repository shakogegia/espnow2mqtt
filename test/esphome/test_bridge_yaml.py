"""What the bridge's installer config and its MQTT login option accept. Compiles nothing.

Run it with ESPHome's Python: `make test-yaml`.
"""

import re
import unittest

from test_device_yaml import ROOT, esphome

INSTALLER = (ROOT / "firmware" / "bridge-installer.yaml").read_text()


class Installer(unittest.TestCase):
    def config(self, text: str) -> tuple[int, str]:
        code, output, _ = esphome(["-s", "source", str(ROOT / "components"), "config"], text)
        return code, output

    def test_every_chip_with_wifi(self):
        for chip in ("esp32", "esp32s2", "esp32s3", "esp32c2", "esp32c3", "esp32c5", "esp32c6", "esp32c61", "esp32s31"):
            with self.subTest(chip=chip):
                code, output = self.config(INSTALLER.replace("chip: esp32\n", f"chip: {chip}\n"))
                self.assertEqual(code, 0, output)

    def test_it_has_no_secrets(self):
        self.assertNotIn("!secret", INSTALLER)

    def test_the_client_must_wait_for_a_login(self):
        code, output = self.config(INSTALLER.replace("enable_on_boot: false", "enable_on_boot: true"))
        self.assertNotEqual(code, 0)
        self.assertIn("needs 'enable_on_boot: false' under 'mqtt'", output)

    def test_a_login_needs_encryption(self):
        code, output = self.config(re.sub(r"(?m)^  encryption:\n", "", INSTALLER))
        self.assertNotEqual(code, 0)
        self.assertIn("needs 'encryption:' under 'api'", output)


if __name__ == "__main__":
    unittest.main()
