"""What the bridge's installer config and its MQTT login option accept. Compiles nothing.

Run it with ESPHome's Python: `make test-yaml`.
"""

import re
import unittest

from test_device_yaml import BRIDGE, ROOT, SECRETS, esphome

USB = (ROOT / "firmware" / "bridge-usb.yaml").read_text()
USB_WITHOUT_UPDATES = USB.replace(
    "ota:\n  - platform: espnow2mqtt\n    manifest: ${update_manifest}\n", ""
)
ETHERNET = (ROOT / "firmware" / "bridge-ethernet.yaml").read_text()
INSTALLER = (ROOT / "firmware" / "bridge-installer.yaml").read_text()


class Installer(unittest.TestCase):
    def config(self, text: str) -> tuple[int, str]:
        code, output, _ = esphome(["-s", "source", str(ROOT / "components"), "config"], text)
        return code, output

    def test_every_chip_with_wifi(self):
        for chip in (
            "esp32",
            "esp32s2",
            "esp32s3",
            "esp32c2",
            "esp32c3",
            "esp32c5",
            "esp32c6",
            "esp32c61",
            "esp32s31",
        ):
            with self.subTest(chip=chip):
                code, output = self.config(INSTALLER.replace("chip: esp32\n", f"chip: {chip}\n"))
                self.assertEqual(code, 0, output)

    def test_it_has_no_secrets(self):
        self.assertNotIn("!secret", INSTALLER)

    def test_the_client_must_wait_for_a_login(self):
        code, output = self.config(
            INSTALLER.replace("enable_on_boot: false", "enable_on_boot: true")
        )
        self.assertNotEqual(code, 0)
        self.assertIn("needs 'enable_on_boot: false' under 'mqtt'", output)

    def test_a_login_needs_encryption(self):
        code, output = self.config(re.sub(r"(?m)^  encryption:\n", "", INSTALLER))
        self.assertNotEqual(code, 0)
        self.assertIn("needs 'encryption:' under 'api'", output)


class Usb(unittest.TestCase):
    def config(self, text: str) -> tuple[int, str]:
        code, output, _ = esphome(["-s", "source", str(ROOT / "components"), "config"], text)
        return code, output

    def refuses(self, text: str, why: str) -> None:
        code, output = self.config(text)
        self.assertNotEqual(code, 0)
        self.assertIn(why, output)

    def test_every_chip_with_wifi(self):
        uart = USB.replace("logger:\n", "logger:\n  hardware_uart: UART0\n")
        for chip in (
            "esp32",
            "esp32s2",
            "esp32s3",
            "esp32c2",
            "esp32c3",
            "esp32c5",
            "esp32c6",
            "esp32c61",
            "esp32s31",
        ):
            for text in (USB, uart):
                with self.subTest(chip=chip, uart=text is uart):
                    code, output = self.config(text.replace("chip: esp32\n", f"chip: {chip}\n"))
                    self.assertEqual(code, 0, output)

    def test_it_has_no_secrets(self):
        self.assertNotIn("!secret", USB)

    def test_the_cable_replaces_the_network(self):
        self.refuses(USB + "\nwifi:\n  ap:\n", "works without 'wifi:'")

    def test_the_port_must_be_there(self):
        self.refuses(
            USB.replace("logger:\n", "logger:\n  baud_rate: 0\n"), "with a baud rate above 0"
        )
        self.refuses(USB.replace("logger:\n", ""), "with a baud rate above 0")

    def test_a_bridge_on_wifi_still_needs_both(self):
        self.refuses(
            USB_WITHOUT_UPDATES.replace("  connection: usb\n", ""),
            "needs 'wifi:', unless it has 'connection: usb'",
        )

    def test_only_a_bridge_without_a_router_chooses_its_channel(self):
        self.assertIn("  choose_channel: true\n", USB)
        self.refuses(
            INSTALLER.replace("  id: bridge\n", "  id: bridge\n  choose_channel: true\n"),
            "uses the channel of the router",
        )
        for text, chooses in ((USB, True), (USB.replace("  choose_channel: true\n", ""), False)):
            with self.subTest(chooses=chooses):
                _, generated = generate(self, text, "esp32c3")
                self.assertEqual("set_choose()" in generated, chooses)

    def test_where_updates_come_from(self):
        self.assertIn("\n  update_manifest: https://", USB)
        self.refuses(
            USB.replace("update_manifest: https:", "update_manifest: http:"),
            "must start with https://",
        )
        ota = "ota:\n  - platform: espnow2mqtt\n    manifest: https://example.com/manifest.json\n"
        self.refuses(INSTALLER.replace("ota:\n", ota), "for a bridge with 'connection: usb'")
        # With your own changes, updates from the website would remove them
        code, output = self.config(USB_WITHOUT_UPDATES)
        self.assertEqual(code, 0, output)


class Ethernet(unittest.TestCase):
    PAGE = (ROOT / "docs" / "ethernet.md").read_text()
    PINS = re.compile(r"(?m)^ethernet:\n(?:  .*\n)+")

    def config(self, text: str) -> tuple[int, str]:
        files = {"secrets.yaml": SECRETS}
        code, output, _ = esphome(["-s", "source", str(ROOT / "components"), "config"], text, files)
        return code, output

    def refuses(self, text: str, why: str) -> None:
        self.assertNotEqual(text, ETHERNET)
        code, output = self.config(text)
        self.assertNotEqual(code, 0)
        self.assertIn(why, output)

    def test_the_boards_of_the_guide(self):
        boards = self.PINS.findall(self.PAGE)
        self.assertGreaterEqual(len(boards), 4)
        self.assertIn(self.PINS.search(ETHERNET)[0], boards)
        for pins in boards:
            chip = "esp32s3" if "W5500" in pins else "esp32"
            with self.subTest(pins=pins):
                text = self.PINS.sub(pins, ETHERNET).replace(
                    "  variant: esp32\n", f"  variant: {chip}\n"
                )
                code, output = self.config(text)
                self.assertEqual(code, 0, output)

    def test_it_needs_no_wifi(self):
        self.assertNotIn("wifi_", ETHERNET)
        self.refuses(ETHERNET + "\nwifi:\n  ap:\n", "works without 'wifi:'")

    def test_it_needs_the_pins_and_the_broker(self):
        self.refuses(
            self.PINS.sub("network:\n", ETHERNET), "needs 'ethernet:', with the pins of your board"
        )
        self.refuses(re.sub(r"(?m)^mqtt:\n(?:  .*\n)+", "", ETHERNET), "espnow2mqtt needs 'mqtt:'")

    def test_the_line_that_somebody_forgets(self):
        self.refuses(ETHERNET.replace("  connection: ethernet\n", ""), "or 'connection: ethernet'")

    def test_it_keeps_the_radio(self):
        """Without a 'wifi:', ESPHome turns it off for a board with a network cable."""
        _, generated = generate(self, ETHERNET, "esp32")
        self.assertTrue("set_choose()" in generated)
        self.assertTrue("CONFIG_ESP_WIFI_SOFTAP_SUPPORT=n" in generated)  # it reads the right file
        self.assertFalse("CONFIG_ESP_WIFI_ENABLED=n" in generated)


class Tls(unittest.TestCase):
    """What docs/install.md says about a broker with TLS. Only a bridge with its own YAML can have it."""

    PAGE = (ROOT / "docs" / "install.md").read_text()

    def has(self, options: str, **parts: bool) -> None:
        text = BRIDGE.replace("\nmqtt:\n", "\nmqtt:\n" + options)
        self.assertNotEqual(text, BRIDGE)
        generated = generate(self, text, "esp32c3")[1]
        for part, is_there in parts.items():
            # Not assertIn, which would print all of the generated code
            self.assertEqual(part in generated, is_there, part)

    def test_the_config_of_the_guide(self):
        found = re.search(r"\{#tls\}\n.*?```yaml\nmqtt:\n(.*?)```", self.PAGE, re.S)
        self.assertIsNotNone(found)
        self.has(
            found[1],
            USE_MQTT_TLS=True,
            set_broker_port=True,
            set_ca_certificate=True,
            USE_MQTT_CERT_BUNDLE=False,
            USE_MQTT_TLS_INSECURE=False,
            set_skip_cert_cn_check=False,
        )
        self.assertIn("  port: 8883\n", found[1])

    def test_a_certificate_of_a_public_authority(self):
        self.has(
            "  tls: true\n",
            USE_MQTT_TLS=True,
            USE_MQTT_CERT_BUNDLE=True,
            USE_MQTT_TLS_INSECURE=False,
        )

    def test_websockets(self):
        for transport, tls in (("ws", False), ("wss", True)):
            with self.subTest(transport):
                self.has(f"  transport: {transport}\n", set_transport=True, USE_MQTT_TLS=tls)

    def test_the_bridge_without_the_options_has_none_of_it(self):
        self.assertNotIn("USE_MQTT_TLS", generate(self, BRIDGE, "esp32c3")[1])
        self.assertIn("/install#tls\n", BRIDGE)


class Name(unittest.TestCase):
    def config(self, name: str) -> tuple[int, str]:
        text = INSTALLER.replace("  id: bridge\n", f"  id: bridge\n  name: {name}\n")
        code, output, _ = esphome(["-s", "source", str(ROOT / "components"), "config"], text)
        return code, output

    def test_good_names(self):
        for name in ("garage", "bridge_2", '"2"'):
            with self.subTest(name=name):
                code, output = self.config(name)
                self.assertEqual(code, 0, output)

    def test_names_that_break_topics(self):
        for name in ("Garage", "a/b", "a-b", '"#"', '""', "firmware", '"246f28a1b2c3"', "a" * 33):
            with self.subTest(name=name):
                code, output = self.config(name)
                self.assertNotEqual(code, 0)
                self.assertRegex(output, "MQTT topics|Take another name")

    def test_nobody_has_to_write_the_availability_messages(self):
        for text in (BRIDGE, INSTALLER):
            self.assertNotIn("birth_message", text)


def generate(test: unittest.TestCase, text: str, chip: str) -> tuple[str, str]:
    code, output, generated = esphome(
        ["-s", "source", str(ROOT / "components"), "compile", "--only-generate"],
        text.replace("variant: esp32\n", f"variant: {chip}\n").replace(
            "chip: esp32\n", f"chip: {chip}\n"
        ),
        {"secrets.yaml": SECRETS},
    )
    test.assertEqual(code, 0, output)
    return output, generated


class Temperature(unittest.TestCase):
    DEFINE = "USE_ESPNOW2MQTT_TEMPERATURE"

    def test_every_chip_but_the_first(self):
        for text in (BRIDGE, USB):
            with self.subTest(usb=text is USB):
                self.assertIn(self.DEFINE, generate(self, text, "esp32c3")[1])
                self.assertNotIn(self.DEFINE, generate(self, text, "esp32")[1])

    def test_it_leaves_the_sensor_to_the_yaml(self):
        for platform, is_there in (("internal_temperature", False), ("uptime", True)):
            text = BRIDGE + f"\nsensor:\n  - platform: {platform}\n    name: Mine\n"
            with self.subTest(platform=platform):
                self.assertEqual(self.DEFINE in generate(self, text, "esp32s3")[1], is_there)


class Led(unittest.TestCase):
    def test_the_lines_in_the_bridge_config(self):
        lines = re.search(r"(?m)^  # led_pin:\n(?:  #   .*\n)+", BRIDGE)[0]
        text = BRIDGE.replace(lines, lines.replace("  # ", "  "))
        output, generated = generate(self, text, "esp32c3")
        self.assertIn("set_led_pin(", generated)
        self.assertIn("set_pin(::GPIO_NUM_8)", generated)
        self.assertIn("set_inverted(true)", generated)
        self.assertNotIn("strapping", output)

    def test_only_a_number(self):
        _, generated = generate(self, BRIDGE.rstrip() + "\n  led_pin: GPIO4\n", "esp32")
        self.assertIn("set_pin(::GPIO_NUM_4)", generated)

    def test_none_by_default(self):
        _, generated = generate(self, BRIDGE, "esp32")
        self.assertNotIn("set_led_pin(", generated)
        self.assertNotIn("set_color_led_pin(", generated)

    def test_a_color_led(self):
        _, generated = generate(self, BRIDGE.rstrip() + "\n  color_led_pin: GPIO48\n", "esp32s3")
        self.assertIn("set_color_led_pin(48)", generated)
        self.assertNotIn("set_led_pin(", generated)

    def test_a_color_led_that_can_not_work(self):
        for chip, lines, problem in (
            ("esp32c2", "color_led_pin: GPIO8", "can't control a color LED"),
            ("esp32s3", "color_led_pin: {number: GPIO48, inverted: true}", "no 'inverted'"),
            ("esp32s3", "color_led_pin: GPIO48\n  led_pin: GPIO4", "led_pin"),
        ):
            with self.subTest(lines=lines, chip=chip):
                code, output, _ = esphome(
                    ["-s", "source", str(ROOT / "components"), "config"],
                    BRIDGE.rstrip().replace("variant: esp32\n", f"variant: {chip}\n")
                    + f"\n  {lines}\n",
                    {"secrets.yaml": SECRETS},
                )
                self.assertNotEqual(code, 0)
                self.assertIn(problem, output)


if __name__ == "__main__":
    unittest.main()
