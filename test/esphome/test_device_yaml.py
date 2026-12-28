"""What espnow2mqtt_device accepts, refuses and generates. Compiles nothing.

Run it with ESPHome's Python: `make test-yaml`.
"""

from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[2]

GITHUB = "github://shakogegia/espnow2mqtt@stable"

NETWORK = ("HTTPS_PROXY", "NO_PROXY", "REQUESTS_CA_BUNDLE", "SSL_CERT_FILE")

PUBLIC_KEY = (
    "BCbvzr0O6eNKZpGH4Ys6kSKy9zOUW2Scyfn5Ien52tgSkCOL3pzHuzMNFQxncE3SWucFUgV0S28xv0BwdFhy0OY="
)

BASE = f"""
esphome: {{name: test}}
esp32: {{variant: esp32c3, framework: {{type: esp-idf}}}}
logger:
external_components:
  - source: {{type: local, path: {ROOT / "components"}}}
    components: [espnow2mqtt_device]
sensor:
  - {{platform: template, id: Temperature, name: Outside, accuracy_decimals: 1}}
  - {{platform: template, id: humidity, name: Humidity}}
  - {{platform: template, id: {"long_" * 7}, name: Long}}
switch:
  - {{platform: template, id: relay, name: Relay, optimistic: true}}
"""


ESP8266 = BASE.replace(
    "esp32: {variant: esp32c3, framework: {type: esp-idf}}", "esp8266: {board: d1_mini}"
)


def esphome(
    command: list[str], text: str, files: dict[str, str] | None = None
) -> tuple[int, str, str]:
    """The exit code, the output and the generated main.cpp, defines.h and sdkconfig, if any."""
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "test.yaml"
        path.write_text(text)
        for name, content in (files or {}).items():
            (Path(folder) / name).parent.mkdir(parents=True, exist_ok=True)
            (Path(folder) / name).write_text(content)
        run = subprocess.run(
            [sys.executable, "-m", "esphome", *command, str(path)],
            capture_output=True,
            text=True,
            timeout=120,
            env={
                "PATH": "/usr/bin:/bin",
                "HOME": str(Path.home()),
                "ESPHOME_DATA_DIR": folder,
                # To download a font
                **{name: os.environ[name] for name in NETWORK if name in os.environ},
            },
        )
        names = ("src/main.cpp", "src/esphome/core/defines.h", "sdkconfig.*.esphomeinternal")
        files = [path for name in names for path in Path(folder).rglob(name)]
        generated = "\n".join(p.read_text() for p in files)
        # A long message is wrapped
        return run.returncode, " ".join((run.stdout + run.stderr).split()), generated


BRIDGE = (ROOT / "firmware/bridge.yaml").read_text()
SECRETS = (ROOT / "firmware/secrets.example.yaml").read_text()
BACKUP_KEY = "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8="


class SameLimits(unittest.TestCase):
    """The YAML refuses what the library would refuse on the device, so its limits are written twice."""

    PLACES = {
        "MAX_ENTITIES": (
            "lib/espnow2mqtt/src/espnow2mqtt/description.h",
            r"kMaxStoredEntities = (\d+)",
        ),
        "MAX_KEY": ("lib/espnow2mqtt/src/espnow2mqtt/description.cpp", r"kMaxKey = (\d+)"),
        "MAX_STRING": ("lib/espnow2mqtt/src/espnow2mqtt/bytes.h", r"kMaxString = (\d+)"),
        "MAX_VERSION": (
            "lib/espnow2mqtt/src/espnow2mqtt/firmware.h",
            r"kMaxFirmwareVersion = (\d+)",
        ),
        "MAX_PAIRING_CODE": (
            "lib/espnow2mqtt/src/espnow2mqtt/pairing.h",
            r"kMaxPairingCode = (\d+)",
        ),
        "PUBLIC_KEY_SIZE": (
            "lib/espnow2mqtt/src/espnow2mqtt/crypto.h",
            r"SigningKey = std::array<uint8_t, (\d+)>",
        ),
        "FLASH_BYTES": (
            "lib/espnow2mqtt/src/espnow2mqtt/device.h",
            r"sizeof\(DeviceFlash\) == (\d+)",
        ),
        "RTC_BYTES": (
            "components/espnow2mqtt_device/espnow2mqtt_device.cpp",
            r"sizeof\(e2m::DeviceRtc\) == (\d+)",
        ),
        "MAX_OPTIONAL": (
            "components/espnow2mqtt_device/espnow2mqtt_device.cpp",
            r"MAX_OPTIONAL = (\d+)",
        ),
        "MAX_ACTION_VALUES": (
            "lib/espnow2mqtt/src/espnow2mqtt/action.h",
            r"kMaxActionValues = (\d+)",
        ),
    }

    def test_the_component_has_the_limits_of_the_code(self):
        sys.path.insert(0, str(ROOT / "components"))
        from espnow2mqtt_device import const as component  # noqa: PLC0415

        for name, (file, pattern) in self.PLACES.items():
            with self.subTest(name):
                found = re.search(pattern, (ROOT / file).read_text())
                self.assertIsNotNone(found, f"{file} no longer has {pattern}")
                self.assertEqual(getattr(component, name), int(found[1]))


class PastedFiles(unittest.TestCase):
    """The files that people paste into ESPHome and set their chip in."""

    EXAMPLES = sorted((ROOT / "examples/esphome").glob("*.yaml"))

    def test_the_board_is_no_substitution(self):
        # ESPHome's dashboard looks it up in the text, and shows an error for ${chip}
        for path in [*self.EXAMPLES, ROOT / "firmware/bridge.yaml"]:
            with self.subTest(path.name):
                boards = re.findall(r"^  (?:variant|board): ([^*].*)$", path.read_text(), re.M)
                self.assertEqual(len(boards), 1)
                self.assertRegex(boards[0], r"^\w+( +#.*)?$")

    def test_an_update_of_main_is_used_at_once(self):
        # By default, ESPHome uses its copy of main for a day, also if that has a bug that is fixed
        files = [*self.EXAMPLES, ROOT / "firmware/bridge.yaml", ROOT / "docs/esphome.md"]
        for path in files:
            with self.subTest(path.name):
                sources = re.findall(
                    r"^( *)- source: (?:\$\{source\}|github://.*)\n(.*)$", path.read_text(), re.M
                )
                self.assertEqual(len(sources), 1)
                indent, line = sources[0]
                self.assertRegex(line, rf"^{indent}  refresh: 0s( +#.*)?$")

    def test_an_older_esphome_says_that_it_is_too_old(self):
        old = (
            "import runpy, esphome.const; esphome.const.__version__ = '2026.11.3'; "
            "runpy.run_module('esphome', run_name='__main__')"
        )
        for name, path in (
            ("device", "examples/esphome/light.yaml"),
            ("bridge", "firmware/bridge.yaml"),
        ):
            with self.subTest(name), tempfile.TemporaryDirectory() as folder:
                text = (ROOT / path).read_text().replace(GITHUB, str(ROOT / "components"))
                (Path(folder) / "test.yaml").write_text(text)
                (Path(folder) / "secrets.yaml").write_text(SECRETS)
                run = subprocess.run(
                    [sys.executable, "-c", old, "config", f"{folder}/test.yaml"],
                    capture_output=True,
                    text=True,
                    timeout=60,
                )
                self.assertNotEqual(run.returncode, 0)
                output = run.stdout + run.stderr
                self.assertIn("needs ESPHome 2026.12 or later, and this is 2026.11.3.", output)
                self.assertNotIn("Traceback", output)

    def test_the_library_is_no_copy(self):
        # PlatformIO copies a file:// library once, and doesn't look at the original again
        for component in ("espnow2mqtt", "espnow2mqtt_device"):
            text = (ROOT / "components" / component / "__init__.py").read_text()
            self.assertEqual(text.count("cg.add_library("), 1)
            self.assertIn('.replace("file://", "symlink://", 1))', text)

    def test_esphome_accepts_them_all(self):
        texts = {path.name: path.read_text() for path in self.EXAMPLES}
        # The first device of a new user
        page = (ROOT / "docs/esphome.md").read_text()
        (first,) = re.findall(r"^```yaml\n(esphome:.*?)```", page, re.S | re.M)
        texts["esphome.md"] = first
        secrets = "pairing_code: 0123456789abcdef"

        def generate(text: str) -> tuple[int, str, str]:
            self.assertEqual(text.count(GITHUB), 1)
            text = text.replace(GITHUB, str(ROOT / "components"))
            return esphome(["compile", "--only-generate"], text, {"secrets.yaml": secrets})

        with ThreadPoolExecutor() as pool:
            results = dict(zip(texts, pool.map(generate, texts.values())))
        for name, (code, output, generated) in results.items():
            with self.subTest(name):
                self.assertEqual(code, 0, output)
                self.assertIn("espnow2mqtt_device::Espnow2MqttDevice", generated)

    def test_the_chip_decides_the_pin_of_the_boot_button(self):
        text = (ROOT / "examples/esphome/sensor.yaml").read_text()
        text = text.replace(GITHUB, str(ROOT / "components"))
        for chip, pin in {"esp32": 0, "esp32c3": 9, "esp32c5": 28}.items():
            with self.subTest(chip):
                code, output, _ = esphome(
                    ["config"], text.replace("variant: esp32\n", f"variant: {chip}\n")
                )
                self.assertEqual(code, 0, output)
                self.assertIn(f"variant: {chip.upper()} ", output)
                self.assertIn(f"pin: number: {pin} ", output)


class ReadySensor(unittest.TestCase):
    """The firmware of docs/sensor.md."""

    CHIPS = ("esp32", "esp32s2", "esp32s3", "esp32c2", "esp32c3", "esp32c5", "esp32c6", "esp32c61")

    def config(self, name: str, *options: str) -> tuple[int, str]:
        with tempfile.TemporaryDirectory() as folder:
            run = subprocess.run(
                [
                    sys.executable,
                    "-m",
                    "esphome",
                    "-s",
                    "source",
                    str(ROOT / "components"),
                    *options,
                    "config",
                    str(ROOT / "firmware" / name),
                ],
                capture_output=True,
                text=True,
                timeout=120,
                env={"PATH": "/usr/bin:/bin", "HOME": str(Path.home()), "ESPHOME_DATA_DIR": folder},
            )
        return run.returncode, run.stdout + run.stderr

    def documented_pins(self) -> dict[str, list[int]]:
        text = (ROOT / "docs/sensor.md").read_text()
        table = text.split("| Chip |")[1].split("\n\n")[0]
        pins = {}
        for row in table.splitlines()[2:]:
            chips, *cells = [cell.strip() for cell in row.strip("|").split("|")]
            for chip in chips.split(", "):
                pins[chip.lower().replace("-", "")] = [int(cell.split()[0]) for cell in cells]
        return pins

    def test_esphome_accepts_it_with_the_pins_of_the_docs(self):
        documented = self.documented_pins()
        self.assertEqual(set(documented), {*self.CHIPS, "esp8266"})
        with ThreadPoolExecutor() as pool:
            results = {
                chip: pool.submit(self.config, "sensor-esp32.yaml", "-s", "chip", chip)
                for chip in self.CHIPS
            }
            results["esp8266"] = pool.submit(self.config, "sensor-esp8266.yaml")
        for chip, result in results.items():
            with self.subTest(chip):
                code, output = result.result()
                self.assertEqual(code, 0, output)
                self.assertNotIn("WARNING", output)
                pins = re.search(r"^  pins:\n((?:    \w+: \d+\n)+)", output, re.M)[1]
                used = {key: int(pin) for key, pin in re.findall(r"(\w+): (\d+)", pins)}
                self.assertEqual(
                    [used[key] for key in ("sda", "scl", "dht", "probe", "contact")],
                    documented[chip],
                )


class BridgeBackupKey(unittest.TestCase):
    def check(self, key: str) -> tuple[int, str]:
        text = BRIDGE.replace("  # backup_key: !secret backup_key", f"  backup_key: '{key}'")
        self.assertIn(key, text)
        text = text.replace(GITHUB, str(ROOT / "components"))
        code, output, _ = esphome(["config"], text, {"secrets.yaml": SECRETS})
        return code, output

    def test_32_bytes_are_accepted_and_hidden(self):
        code, output = self.check(BACKUP_KEY)
        self.assertEqual(code, 0, output)
        self.assertIn(f"backup_key: \\033[8m{BACKUP_KEY}", output)  # the terminal hides it

    def test_a_password_is_refused(self):
        for key in ("correct horse battery staple", "AAECAwQFBgcICQoLDA0ODw==", "x"):
            code, output = self.check(key)
            self.assertNotEqual(code, 0)
            self.assertIn("openssl rand -base64 32", output)


class Refused(unittest.TestCase):
    def refuse(self, text: str, message: str, base: str = BASE) -> None:
        code, output, _ = esphome(["config"], base + text)
        self.assertNotEqual(code, 0, "it was accepted")
        self.assertIn(message, output)

    def test_wifi(self):
        self.refuse(
            "wifi: {ssid: a, password: abcdefgh}\nespnow2mqtt_device: {sensors: [humidity]}",
            "espnow2mqtt_device uses the radio itself and has no network, so remove 'wifi'",
        )

    def test_a_config_for_wifi_gets_the_whole_list(self):
        self.refuse(
            """
wifi: {ssid: a, password: abcdefgh}
api:
ota: [{platform: esphome}]
time: {platform: homeassistant}
binary_sensor:
  - {platform: status, name: Online}
  - {platform: homeassistant, id: sun, entity_id: sun.sun}
  - {platform: homeassistant, id: moon, entity_id: sensor.moon}
espnow2mqtt_device:
""",
            "so remove 'wifi', 'api', 'ota', 'binary_sensor.status', 'binary_sensor.homeassistant' "
            "and 'time.homeassistant'",
        )

    def test_what_is_left_of_a_config_for_wifi(self):
        # ESPHome itself only says that "api" requires "network", if it comes first
        self.refuse(
            "api:\nespnow2mqtt_device:", "so remove 'api'. The device reaches Home Assistant"
        )

    def test_a_cable_can_have_what_needs_a_network(self):
        network = "ethernet: {type: W5500, clk_pin: 4, mosi_pin: 5, miso_pin: 6, cs_pin: 7}\napi:\n"
        code, output, _ = esphome(["config"], BASE + network + "espnow2mqtt_device:")
        self.assertEqual(code, 0, output)

    def test_espnow(self):
        self.refuse(
            "espnow: {channel: 1}\nespnow2mqtt_device: {sensors: [humidity]}",
            "espnow2mqtt_device uses the radio itself and has no network, so remove 'espnow'",
        )

    def test_a_list_with_another_kind_of_entity(self):
        self.refuse(
            "espnow2mqtt_device: {switches: [humidity]}", "doesn't inherit from switch_::Switch"
        )

    def test_a_light_in_the_wrong_list(self):
        self.refuse(
            "espnow2mqtt_device: {lights: [relay]}", "doesn't inherit from light::LightState"
        )

    def test_an_unknown_id(self):
        self.refuse("espnow2mqtt_device: {sensors: [nothing]}", "Couldn't find ID 'nothing'")

    def test_an_id_that_is_too_long_for_a_key(self):
        self.refuse(f"espnow2mqtt_device: {{sensors: [{'long_' * 7}]}}", "with 'key:'")

    def test_a_bad_or_reserved_key(self):
        for key in ("Outside", "a-b", "e2m_signal"):
            with self.subTest(key):
                self.refuse(
                    f"espnow2mqtt_device: {{sensors: [{{id: humidity, key: {key}}}]}}",
                    "can't be a key",
                )

    def test_a_key_twice(self):
        self.refuse(
            "espnow2mqtt_device: {sensors: [humidity], switches: [{id: relay, key: humidity}]}",
            "Two entities have the key 'humidity'",
        )

    def test_a_long_pairing_code(self):
        self.refuse(f"espnow2mqtt_device: {{pairing_code: {'x' * 33}}}", "must have 1 to 32 bytes")

    def test_a_door_without_a_pairing_code_warns(self):
        doors = """
lock:
  - {platform: template, id: front, name: Front, optimistic: true}
cover:
  - {platform: template, id: garage, name: Garage, optimistic: true, device_class: garage}
  - {platform: template, id: blind, name: Blind, optimistic: true, device_class: blind}
"""
        for config, warns in (
            ("{locks: [front]}", True),
            ("{covers: [garage]}", True),
            ("{covers: [blind]}", False),
            (f"{{locks: [front], pairing_code: {'x' * 16}}}", False),
        ):
            code, output, _ = esphome(["config"], BASE + doors + f"espnow2mqtt_device: {config}")
            self.assertEqual(code, 0, output)
            self.assertEqual("can open a door" in output, warns, output)

    def test_an_alarm_without_a_pairing_code_warns(self):
        alarm = """
alarm_control_panel:
  - {platform: template, id: house, name: House, codes: ["1234"]}
"""
        for code, warns in (("", True), (f", pairing_code: {'x' * 16}", False)):
            config = f"espnow2mqtt_device: {{alarm_control_panels: [house]{code}}}"
            result, output, _ = esphome(["config"], BASE + alarm + config)
            self.assertEqual(result, 0, output)
            self.assertEqual("has an alarm" in output, warns, output)

    def test_a_short_pairing_code_only_warns(self):
        for size, warns in ((5, True), (6, False)):
            code, output, _ = esphome(
                ["config"], BASE + f"espnow2mqtt_device: {{pairing_code: {'x' * size}}}"
            )
            self.assertEqual(code, 0, output)
            self.assertEqual("The pairing code is short" in output, warns)

    def test_bad_paths(self):
        for watch in ("entity_id: light", "entity_id: light.Desk", "entity_id: a.b.c"):
            with self.subTest(watch):
                self.refuse(
                    f"espnow2mqtt_device: {{watch: [{{{watch}, on_value: []}}]}}",
                    "must look like light.desk",
                )
        self.refuse(
            "espnow2mqtt_device: {watch: [{entity_id: a.b, attribute: state, on_value: []}]}",
            "can't be watched",
        )

    def test_an_analog_pin_that_the_radio_needs(self):
        sleep = "deep_sleep: {run_duration: 9s, sleep_duration: 1h}\n"
        always_on = "espnow2mqtt_device: {}"
        for pin, more, warns in (
            (5, always_on, True),
            (4, always_on, False),
            (5, sleep + "espnow2mqtt_device: {sleep_when_delivered: true}", False),
        ):
            text = BASE.replace(
                "sensor:\n", f"sensor:\n  - {{platform: adc, pin: {pin}, id: a}}\n", 1
            )
            code, output, _ = esphome(["config"], text + more)
            self.assertEqual(code, 0, output)
            self.assertEqual("on GPIO5 can fail" in output, warns, output)

    def test_values_that_expire_while_the_device_sleeps(self):
        for expire_after, warns in (("5min", True), ("19min", True), ("20min", False)):
            code, output, _ = esphome(
                ["config"],
                f"{BASE}deep_sleep: {{sleep_duration: 10min}}\n"
                f"espnow2mqtt_device: {{expire_after: {expire_after}}}",
            )
            self.assertEqual(code, 0, output)
            self.assertEqual("makes its sensors unavailable" in output, warns, output)

    def test_sleep_when_delivered_without_deep_sleep(self):
        self.refuse(
            "espnow2mqtt_device: {sleep_when_delivered: true}", "needs the 'deep_sleep' component"
        )

    def test_a_switch_for_the_sleep_without_deep_sleep(self):
        code, output, _ = esphome(["config"], BASE + "espnow2mqtt_device: {sleep_switch: relay}")
        self.assertNotEqual(code, 0)
        self.assertIn("This needs the 'deep_sleep' component", output)

    def test_a_switch_for_the_relay(self):
        self.refuse(
            "espnow2mqtt_device: {relay: true, relay_switch: relay}", "Remove one of the two"
        )
        sleeps = "deep_sleep: {run_duration: 10s, sleep_duration: 1min}\n"
        self.refuse(
            sleeps + "espnow2mqtt_device: {relay_switch: relay}", "also needs a 'sleep_switch'"
        )

    def test_only_a_reading_can_be_optional(self):
        code, output, _ = esphome(
            ["config"], BASE + "espnow2mqtt_device: {switches: [{id: relay, optional: true}]}"
        )
        self.assertNotEqual(code, 0)
        self.assertIn("[optional] is an invalid option", output)

    def test_sleep_when_delivered_without_a_limit(self):
        self.refuse(
            "deep_sleep: {sleep_duration: 1min}\nespnow2mqtt_device: {sleep_when_delivered: true}",
            "needs a 'run_duration'",
        )

    def test_a_device_is_in_one_place(self):
        self.refuse(
            "espnow2mqtt_device: {presence: [{id: keys, name: Keys}, {id: bag, name: Bag}]}",
            "only be in one place",
        )

    def test_a_sleep_that_is_too_long_for_the_presence_warns(self):
        for away_after, warns in (("119s", True), ("2min", False)):
            code, output, _ = esphome(
                ["config"],
                BASE
                + "deep_sleep: {sleep_duration: 1min}\n"
                + f"espnow2mqtt_device: {{presence: [{{id: keys, name: Keys, away_after: {away_after}}}]}}",
            )
            self.assertEqual(code, 0, output)
            self.assertEqual("as soon as one packet gets lost" in output, warns, output)

    def test_a_relay_that_sleeps(self):
        self.refuse(
            "deep_sleep: {sleep_duration: 1min}\nespnow2mqtt_device: {relay: true}",
            "A relay must always be on",
        )

    def test_a_call_that_does_not_fit(self):
        self.refuse(
            f"""
espnow2mqtt_device:
interval:
  - interval: 1min
    then:
      - espnow2mqtt_device.call: {{action: a.b, data: {{text: {"x" * 200}}}}}
""",
            "but only 200 fit",
        )

    def test_updates_that_can_not_work(self):
        good = {"product": "garden", "build": "3", "public_key": PUBLIC_KEY}
        for field, value, message in (
            ("product", "Garden", "can't be a product"),
            ("build", "0", "value must be at least 1"),
            ("public_key", PUBLIC_KEY[4:], "tools/ota.py key"),
            ("version", "x" * 32, "at most 31 bytes"),
            ("version", 1.10, "Must be string"),
        ):
            with self.subTest(field):
                fields = ", ".join(f"{k}: {v!r}" for k, v in {**good, field: value}.items())
                self.refuse(f"espnow2mqtt_device: {{updates: {{{fields}}}}}", message)

    def test_a_chip_without_wifi(self):
        self.refuse(
            "espnow2mqtt_device:", "ESP-NOW is not available on", BASE.replace("esp32c3", "esp32h2")
        )

    def test_another_platform(self):
        self.refuse(
            "espnow2mqtt_device:",
            "only available on",
            BASE.replace("esp32: {variant: esp32c3, framework: {type: esp-idf}}", "host:"),
        )

    def test_wifi_on_an_esp8266(self):
        self.refuse(
            "wifi: {ssid: a, password: abcdefgh}\nespnow2mqtt_device: {sensors: [humidity]}",
            "espnow2mqtt_device uses the radio itself and has no network, so remove 'wifi'",
            ESP8266,
        )


class Esp8266(unittest.TestCase):
    def test_is_accepted(self):
        code, output, _ = esphome(["config"], ESP8266 + "espnow2mqtt_device: {sensors: [humidity]}")
        self.assertEqual(code, 0, output)

    UPDATES = f"public_key: {PUBLIC_KEY!r}, product: garden, build: 1"

    def test_takes_updates_only_if_the_user_accepts_the_risk(self):
        for more in ("", ", accept_risk: false"):
            with self.subTest(more):
                code, output, _ = esphome(
                    ["config"],
                    ESP8266 + f"espnow2mqtt_device: {{updates: {{{self.UPDATES}{more}}}}}",
                )
                self.assertNotEqual(code, 0)
                output = " ".join(output.split())
                self.assertIn("can't go back to its old firmware", output)
                self.assertIn("connect it to a computer over USB", output)
                self.assertIn("add 'accept_risk: true'", output)

    def test_takes_updates_with_a_warning(self):
        config = f"espnow2mqtt_device: {{updates: {{{self.UPDATES}, accept_risk: true}}}}"
        code, output, main = esphome(["compile", "--only-generate"], ESP8266 + config)
        self.assertEqual(code, 0, output)
        self.assertIn("WARNING An ESP8266 can't go back to its old firmware", output)
        self.assertNotIn("weak battery", output)
        self.assertIn("->set_updates(&espnow2mqtt_updates);", main)
        self.assertNotIn("USE_OTA_ROLLBACK", main)
        _, output, _ = esphome(
            ["config"], ESP8266 + "deep_sleep: {sleep_duration: 1min}\n" + config
        )
        self.assertIn("don't update with a weak battery", output)


class LongRange(unittest.TestCase):
    CONFIG = "espnow2mqtt_device: {id: bridge, long_range: true}"

    def test_is_generated(self):
        code, output, main = esphome(["compile", "--only-generate"], BASE + self.CONFIG)
        self.assertEqual(code, 0, output)
        self.assertIn("bridge->set_long_range(true);", main)

    def test_a_chip_without_it(self):
        for base, reason in (
            (ESP8266, "An ESP8266 doesn't have Long Range mode"),
            (BASE.replace("esp32c3", "esp32c2"), "Long Range mode is not available on ESP32C2"),
        ):
            code, output, _ = esphome(["config"], base + self.CONFIG)
            self.assertNotEqual(code, 0)
            self.assertIn(reason, output)
            code, output, _ = esphome(["config"], base + self.CONFIG.replace("true", "false"))
            self.assertEqual(code, 0, output)


class Relay(unittest.TestCase):
    def test_is_generated(self):
        config = "espnow2mqtt_device: {id: bridge, relay: true}"
        code, output, main = esphome(["compile", "--only-generate"], BASE + config)
        self.assertEqual(code, 0, output)
        self.assertIn("bridge->set_relay(true);", main)
        self.assertNotIn("set_flash_lights", main)  # older bridges refuse what it does


class FlashingLights(unittest.TestCase):
    def test_is_generated(self):
        config = "espnow2mqtt_device: {id: bridge, flash_lights: true}"
        code, output, main = esphome(["compile", "--only-generate"], BASE + config)
        self.assertEqual(code, 0, output)
        self.assertIn("bridge->set_flash_lights(true);", main)


class Warnings(unittest.TestCase):
    def generated(self, config: str, base: str = BASE) -> str:
        code, output, main = esphome(["compile", "--only-generate"], base + config)
        self.assertEqual(code, 0, output)
        return main

    def test_go_to_home_assistant(self):
        main = self.generated("espnow2mqtt_device: {id: bridge}")
        self.assertIn("#define USE_ESPNOW2MQTT_LOG", main)
        self.assertIn("#define USE_LOG_LISTENERS", main)
        # Before the setup() of any component, so that it also hears what goes wrong there
        self.assertLess(
            main.index("bridge->listen_to_log(true, false);"), main.index("App.setup();")
        )

    def test_can_be_turned_off(self):
        main = self.generated("espnow2mqtt_device: {id: bridge, send_warnings: false}")
        self.assertNotIn("USE_ESPNOW2MQTT_LOG", main)
        self.assertNotIn("listen_to_log(", main)

    def test_a_live_log(self):
        main = self.generated(
            "espnow2mqtt_device: {id: bridge, live_log: true, send_warnings: false}"
        )
        self.assertIn("bridge->listen_to_log(false, true);", main)
        self.assertIn("#define USE_ESPNOW2MQTT_LOG", main)

    def test_a_live_log_keeps_its_key(self):
        chip = BASE.split("sensor:")[0]
        more = "switch: {platform: template, name: Live log, optimistic: true}\n"
        _, _, main = esphome(
            ["compile", "--only-generate"], chip + more + "espnow2mqtt_device: {live_log: true}"
        )
        self.assertIn('->add("live_log_2", ', main)

        more = more.replace("name: Live log", "id: live_log")
        code, output, _ = esphome(
            ["config"], chip + more + "espnow2mqtt_device: {live_log: true, switches: live_log}"
        )
        self.assertNotEqual(code, 0)
        self.assertIn("an entity 'Live log' with the key 'live_log' already", output)

    def test_a_live_log_counts_as_an_entity(self):
        chip = BASE.split("sensor:")[0]
        buttons = "".join(f"  - {{platform: template, name: B{i}}}\n" for i in range(64))
        for live, message in (("true", "not 65. It adds 1 by itself: Live log"), ("false", "")):
            with self.subTest(live=live):
                text = f"{chip}button:\n{buttons}espnow2mqtt_device: {{live_log: {live}}}"
                code, output, _ = esphome(["config"], text)
                self.assertEqual(code != 0, bool(message), output)
                self.assertIn(message, output)

    def test_a_live_log_needs_a_device_that_is_always_on(self):
        code, output, _ = esphome(
            ["config"],
            BASE + "deep_sleep: {sleep_duration: 1min}\nespnow2mqtt_device: {live_log: true}",
        )
        self.assertNotEqual(code, 0)
        self.assertIn("Only a device that is always on has a live log", output)
        code, output, _ = esphome(
            ["config"], BASE.replace("\nlogger:\n", "\n") + "espnow2mqtt_device: {live_log: true}"
        )
        self.assertNotEqual(code, 0)
        self.assertIn("A live log needs ESPHome's 'logger'", output)

    def test_need_a_log(self):
        main = self.generated("espnow2mqtt_device: {id: bridge}", BASE.replace("\nlogger:\n", "\n"))
        self.assertNotIn("USE_ESPNOW2MQTT_LOG", main)
        self.assertNotIn("listen_to_log(", main)


class Examples(unittest.TestCase):
    CHIPS = ("esp32", "esp32s2", "esp32s3", "esp32c2", "esp32c3", "esp32c5", "esp32c6", "esp32c61")

    @staticmethod
    def fits_all(path: Path) -> bool:
        """Whether it finds the pin of the BOOT button by the chip."""
        return "  boot_pin: ${" in path.read_text()

    def test_are_accepted_for_every_chip_that_they_name(self):
        def run(case: tuple[str, str]) -> tuple[int, str, str]:
            name, chip = case
            text = (ROOT / "examples/esphome" / name).read_text()
            text = text.replace(GITHUB, str(ROOT / "components"))
            text = text.replace("  variant: esp32\n", f"  variant: {chip}\n")
            if chip in ("esp32c2", "esp32c61"):  # as the comment in the file says
                text = text.replace("    non_blocking: true ", "    # ")
            return esphome(["config"], text, {"secrets.yaml": "pairing_code: 0123456789abcdef"})

        cases = [
            (path.name, chip)
            for path in sorted((ROOT / "examples/esphome").glob("*.yaml"))
            for chip in (self.CHIPS if self.fits_all(path) else ["esp32"])
        ]
        self.assertGreater(len(cases), 150)
        with ThreadPoolExecutor() as pool:
            for case, (code, output, _) in zip(cases, pool.map(run, cases)):
                with self.subTest(case):
                    self.assertEqual(code, 0, output)

    def test_leave_the_usb_port_alone(self):
        # Its pins on an ESP32-C3. On an ESP32-C5, the flash has them.
        for path in sorted((ROOT / "examples/esphome").glob("*.yaml")):
            if self.fits_all(path):
                with self.subTest(path.name):
                    text = path.read_text()
                    text = text.replace("'GPIO18' if board.variant == 'esp32'", "")
                    text = text.replace("'GPIO19' if board.variant == 'esp32'", "")
                    self.assertNotRegex(text, r"GPIO1[89]")


class DeviceTypes(unittest.TestCase):
    def test_every_list_reaches_the_code(self):
        text = (ROOT / "test/esphome/device-types.yaml").read_text()
        text = text.replace("../../components", str(ROOT / "components"))
        board = "\nesp32: {variant: esp32c3, framework: {type: esp-idf}}\n"
        code, output, main = esphome(["compile", "--only-generate"], text + board)
        self.assertEqual(code, 0, output)
        listed = re.search(r"espnow2mqtt_device:\n(.*?)\n\n", text, re.S)[1]
        own = re.findall(r"- id: (\w+)", listed)
        listed = re.sub(r"  \w+:\n    - (.|\n)*", "", listed)
        ids = [name for ids in re.findall(r"\[(.*)\]", listed) for name in ids.split(", ")] + own
        self.assertEqual(re.findall(r"->add\(\"(\w+)\", \1\);", main), ids)
        self.assertGreater(len(ids), 10)


class AllEntities(unittest.TestCase):
    """Without a list, everything that has a name goes to Home Assistant."""

    CONFIG = BASE.replace("{name: test}", "{name: test, friendly_name: Panel}")
    CONFIG = (
        CONFIG.replace("long_" * 7, "rain")
        + """
i2c: {sda: 4, scl: 5}
light: {platform: binary, name: Lamp, output: out}
output: {platform: gpio, pin: 7, id: out}
time: {platform: ds1307, id: rtc}
datetime: {platform: template, type: time, name: Alarm, optimistic: true}
remote_transmitter: {id: led, pin: 6, carrier_duty_percent: 50%}
infrared: {platform: ir_rf_proxy, name: Remote control, remote_transmitter_id: led}
text_sensor:
  - {platform: template, name: None}
  - {platform: template, name: Secret, internal: true}
  - {platform: template, id: secret_too}
binary_sensor:
  - {platform: template, name: "Tür (Küche)"}
"""
    )
    CONFIG = CONFIG.replace(
        "sensor:\n",
        "sensor:\n  - {platform: sht3xd, temperature: {name: Bath}, humidity: {name: Air, id: wet}}\n",
        1,
    )

    def test_without_a_list(self):
        code, output, main = esphome(
            ["compile", "--only-generate"],
            self.CONFIG + "espnow2mqtt_device:\n",
        )
        self.assertEqual(code, 0, output)
        keys = re.findall(r"->add\(\"(\w+)\", \w+\);", main)
        self.assertEqual(
            keys,
            [
                *("bath", "wet", "temperature", "humidity", "rain", "tur_kuche", "main", "relay"),
                *("lamp", "alarm", "remote_control"),
            ],
        )
        self.assertNotIn("Home Assistant gets only", output)
        self.assertNotIn("can't show this kind of entity", output)
        # ESPHome's own infrared entity is for its API, so the one of this component takes its LED
        made = (
            r'Infrared\("Remote control", ""\);\n\s*\w+_through_the_bridge->set_transmitter\(led\);'
        )
        self.assertRegex(main, made)

    def test_infrared_of_esphome(self):
        chip = BASE.split("\nsensor:")[0]
        parts = """
remote_transmitter: {id: led, pin: 6, carrier_duty_percent: 50%}
remote_receiver: {id: eye, pin: 7}
infrared:
  - {platform: ir_rf_proxy, name: Eye, id: heard, icon: "mdi:eye", remote_receiver_id: eye}
  - {platform: ir_rf_proxy, name: Hidden, internal: true, remote_transmitter_id: led}
  - {platform: ir_rf_proxy, name: Radio, frequency: 433MHz, remote_transmitter_id: led}
"""
        code, output, main = esphome(
            ["compile", "--only-generate"], chip + parts + "espnow2mqtt_device:\n"
        )
        self.assertEqual(code, 0, output)
        self.assertIn('Infrared("Eye", "mdi:eye");', main)
        self.assertRegex(main, r"eye->register_listener\(heard_through_the_bridge\);")
        self.assertEqual(re.findall(r"->add\(\"(\w+)\", \w+\);", main), ["heard"])
        # A radio isn't infrared
        self.assertIn("can't show this kind of entity in Home Assistant: 'Radio'", output)
        self.assertNotIn("Hidden", output.split("Configuration is valid")[-1])

    def test_with_a_list_it_names_the_infrared_of_esphome(self):
        own = "espnow2mqtt_device: {infrared: [{id: mine, name: Mine, %s}]}\n"
        for part, warned in (("transmitter: led", False), ("receiver: eye", True)):
            with self.subTest(part=part):
                more = "remote_receiver: {id: eye, pin: 8}\n" + own % part
                code, output, _ = esphome(["config"], self.CONFIG + more)
                self.assertEqual(code, 0, output)
                self.assertEqual(
                    "the transmitter of 'Remote control' to 'infrared'" in output, warned
                )
                self.assertNotIn("can't show this kind of entity", output)

    def test_radios(self):
        chip = BASE.split("\nsensor:")[0]
        parts = """
remote_transmitter: {id: sender, pin: 6, carrier_duty_percent: 100%}
remote_receiver: {id: ear, pin: 7}
radio_frequency:
  - {platform: ir_rf_proxy, name: Radio, frequency: 433.92MHz, remote_transmitter_id: sender}
  - {platform: ir_rf_proxy, name: Old remotes, id: remotes, remote_receiver_id: ear}
"""
        for options, keys in (
            ("", ["radio", "remotes"]),
            (" {radio_frequencies: [remotes]}", ["remotes"]),
        ):
            with self.subTest(options=options):
                code, output, main = esphome(
                    ["compile", "--only-generate"], f"{chip}{parts}espnow2mqtt_device:{options}\n"
                )
                self.assertEqual(code, 0, output)
                self.assertEqual(re.findall(r"->add\(\"(\w+)\", \w+\);", main), keys)
                self.assertNotIn("can't show this kind of entity", output)
                self.assertEqual("add 'Radio' to 'radio_frequencies'" in output, bool(options))

    def test_a_device_with_nothing_to_show_says_so(self):
        chip = self.CONFIG.split("\nsensor:")[0]
        text = f"{chip}\nsensor: [{{platform: internal_temperature, id: inside%s}}]\nespnow2mqtt_device: {{%s}}\n"
        for name, options, warned in (
            ("", "", True),
            (", name: Inside", "", False),
            ("", "relay: true", False),
            ("", "sensors: [{id: inside, key: a}]", False),
        ):
            with self.subTest(name=name, options=options):
                code, output, _ = esphome(["config"], text % (name, options))
                self.assertEqual(code, 0, output)
                self.assertEqual("Nothing on this device has a 'name'" in output, warned)

    def test_with_a_list_it_names_the_others(self):
        code, output, _ = esphome(
            ["config"], self.CONFIG + "espnow2mqtt_device: {sensors: [humidity, wet]}"
        )
        self.assertEqual(code, 0, output)
        self.assertIn("add 'Bath' to 'sensors', 'Outside' to 'sensors',", output)
        self.assertIn("'Panel' to 'text_sensors', 'Tür (Küche)' to 'binary_sensors'", output)
        self.assertNotIn("Secret", output.split("Configuration is valid")[-1])

    def test_keys_are_short_and_different(self):
        more = f"""
button:
  - {{platform: template, name: Humidity}}
  - {{platform: template, name: {"Long " * 8}}}
  - {{platform: template, name: "温度"}}
espnow2mqtt_device:
"""
        code, output, main = esphome(["compile", "--only-generate"], BASE + more)
        self.assertEqual(code, 0, output)
        keys = re.findall(r"->add\(\"(\w+)\", \w+\);", main)
        cut = "long_long_long_long_long_long_lo"
        self.assertEqual(
            keys,
            ["temperature", "humidity", cut, "relay", "humidity_2", f"{cut[:-3]}_2", "efbd1ec2"],
        )

    def test_no_key_starts_as_those_of_the_library(self):
        names = ("e2m_e2m_light", "💧 e2m_forget 水 水")
        more = "button:\n" + "".join(f"  - {{platform: template, name: {n}}}\n" for n in names)
        code, output, main = esphome(
            ["compile", "--only-generate"], f"{BASE}{more}espnow2mqtt_device:\n"
        )
        self.assertEqual(code, 0, output)
        light, forget = re.findall(r"->add\(\"(\w+)\", \w+\);", main)[-2:]
        self.assertEqual(light, "light")
        self.assertRegex(forget, "^forget_[0-9a-f]{8}$")

    def test_too_much_for_the_bridge(self):
        # As encode() counts it, without the version
        meter = "{platform: template, name: Phase %02d power, unit_of_measurement: W, %s}"
        kind = "device_class: power, state_class: measurement"
        chip = BASE.split("sensor:")[0].replace(
            "{name: test}", "{name: test, friendly_name: Panel}"
        )
        for more, internal, size, warns in (
            ("", "", None, True),
            (" of the heat pump", "", 4266, None),
            (" of the heat pump", ", disabled_by_default: true", 4348, None),
            (" of the heat pump", ", internal: true", None, False),
        ):
            with self.subTest(more=more, internal=internal):
                named = meter.replace(" power,", f" power{more},", 1)
                sensors = [named % (i, kind + internal * (i > 9)) for i in range(47)]
                text = f"{chip}sensor: [{', '.join(sensors)}]\nespnow2mqtt_device:\n"
                code, output, _ = esphome(["config"], text)
                self.assertEqual(code != 0, size is not None, output)
                self.assertEqual(
                    f"of 47 entities take {size} bytes" in output, size is not None, output
                )
                if warns is not None:
                    self.assertEqual("needs a bridge with version 0.33.0 or later" in output, warns)

    def test_the_order_of_names_in_another_alphabet_does_not_matter(self):
        names = [
            "Температура",
            "Влажность",
            "Температура CPU",
            "Комната 2",
            "Кухня 2",
            "温 1",
            "湿 1",
            "💧",
        ]
        found = []
        for order in (names, names[::-1]):
            more = "button:\n" + "".join(f"  - {{platform: template, name: {n}}}\n" for n in order)
            more += '  - {platform: template, name: "Dust in µg"}\nespnow2mqtt_device:\n'
            code, output, main = esphome(["compile", "--only-generate"], BASE + more)
            self.assertEqual(code, 0, output)
            keys = re.findall(r"->add\(\"(\w+)\", \w+\);", main)[-len(names) - 1 :]
            self.assertEqual(keys.pop(), "dust_in_g")
            found.append(dict(zip(order, keys)))
        self.assertEqual(found[0], found[1])
        self.assertEqual(len(set(found[0].values())), len(names))
        self.assertRegex(found[0]["Температура CPU"], "^cpu_[0-9a-f]{8}$")

    def test_sub_devices(self):
        rooms = "{name: test, friendly_name: House, devices: [{id: bath, name: Bath, relation: child}, {id: hall, name: Hall, relation: child}]}"
        more = """
button:
  - {platform: template, name: Fan, device_id: bath}
  - {platform: template, name: Fan, device_id: hall}
  - {platform: template, name: None, device_id: hall}
  - {platform: template, name: Light, device_id: hall, id: mine}
espnow2mqtt_device:
"""
        text = BASE.replace("{name: test}", rooms) + more
        code, output, main = esphome(["compile", "--only-generate"], text)
        self.assertEqual(code, 0, output)
        keys = re.findall(r"->add\(\"(\w+)\", \w+\);", main)
        self.assertEqual(keys[-4:], ["bath_fan", "hall_fan", "hall", "mine"])

    def test_a_tag_scanner_keeps_its_key(self):
        more = """
text_sensor: {platform: template, name: Tag scanner}
interval: [{interval: 1h, then: [espnow2mqtt_device.tag_scanned: 04-A2-B3]}]
espnow2mqtt_device:
"""
        code, output, main = esphome(["compile", "--only-generate"], BASE + more)
        self.assertEqual(code, 0, output)
        self.assertIn('->add("tag_scanner_2", ', main)

        more = more.replace("name: Tag scanner", "id: tag_scanner")
        code, output, _ = esphome(["config"], BASE + more + "  text_sensors: tag_scanner\n")
        self.assertNotEqual(code, 0)
        self.assertIn("an entity 'Tag scanner' with the key 'tag_scanner' already", output)

    def test_too_many(self):
        more = "button:\n" + "".join(
            f"  - {{platform: template, name: Button {i}}}\n" for i in range(61)
        )
        code, output, _ = esphome(["config"], BASE + more + "espnow2mqtt_device:\n")
        self.assertNotEqual(code, 0)
        self.assertIn(
            "A device can have 64 entities, not 65. Give 'internal: true' to 1 that you don't "
            "need in Home Assistant. A device that needs all of them has to stay on its network",
            output,
        )
        # With lists, the advice is about the lists
        more = "button:\n" + "".join(f"  - {{platform: template, id: b{i}}}\n" for i in range(66))
        listed = ", ".join(f"b{i}" for i in range(66))
        code, output, _ = esphome(
            ["config"], f"{BASE}{more}espnow2mqtt_device:\n  buttons: [{listed}]\n"
        )
        self.assertNotEqual(code, 0)
        self.assertIn("Take 2 out of the lists", output)


class Sirens(unittest.TestCase):
    def check(self, siren: str) -> tuple[int, str]:
        actions = "turn_on_action: [logger.log: loud], turn_off_action: [logger.log: quiet]"
        device = f"espnow2mqtt_device: {{sirens: {{id: horn, name: Horn, {siren} {actions}}}}}"
        code, output, _ = esphome(["config"], BASE + device)
        return code, output

    def test_a_siren_needs_only_its_actions(self):
        code, output = self.check("")
        self.assertEqual(code, 0, output)

    def test_a_number_is_no_tone(self):
        code, output = self.check('tones: ["1"],')
        self.assertNotEqual(code, 0)
        self.assertIn("can't be a tone", output)


class Actions(unittest.TestCase):
    """Actions with values, as under `api:` on Wi-Fi."""

    SHOW = """
espnow2mqtt_device:
  actions:
    - action: show
      variables: {line: string, seconds: int, bright: bool, Volume: float}
      then:
        - lambda: 'ESP_LOGI("show", "%s %d %d %f", line.c_str(), (int) seconds, (int) bright, Volume);'
    - action: beep
      then:
        - logger.log: Beep
"""

    def check(self, actions: str) -> tuple[int, str]:
        code, output, _ = esphome(
            ["config"], f"{BASE}espnow2mqtt_device: {{actions: [{actions}]}}\n"
        )
        return code, output

    def test_actions_with_and_without_values(self):
        code, output, main = esphome(["compile", "--only-generate"], BASE + self.SHOW)
        self.assertEqual(code, 0, output)
        made = 'ActionTrigger<std::string, int32_t, bool, float>({"line", "seconds", "bright", "Volume"});'
        self.assertIn(made, main)
        self.assertIn("ActionTrigger<>({});", main)
        # The entities with a name still go to Home Assistant by themselves, in front of the actions
        keys = re.findall(r"->add\(\"(\w+)\", \w+\);", main)
        self.assertEqual(
            keys, ["temperature", "humidity", "long_" * 6 + "lo", "relay", "show", "beep"]
        )

    def test_actions_are_enough_for_a_device(self):
        chip = BASE.split("\nsensor:")[0]
        code, output, _ = esphome(["config"], chip + self.SHOW)
        self.assertEqual(code, 0, output)
        self.assertNotIn("Nothing on this device has a 'name'", output)

    def test_what_an_action_can_not_have(self):
        then = "then: [logger.log: x]"
        for actions, said in (
            (f"{{action: Show, {then}}}", "can't be a key"),
            (
                f"{{action: show, variables: {{lines: 'string[]'}}, {then}}}",
                "Unknown value 'string[]'",
            ),
            (
                f"{{action: show, variables: {{class: int}}, {then}}}",
                "[class] is an invalid option",
            ),
            (f"{{action: show, variables: {{{'long_' * 12}: bool}}, {then}}}", "is too long"),
            (
                f"{{action: show, {then}}}, {{action: show, {then}}}",
                "the name of another action already",
            ),
            (f"{{action: relay, {then}}}", "'relay' is the key of an entity"),
            ("{action: show}", "'then' is a required option"),
            (
                f"{{action: show, variables: {{{', '.join(f'v{i}: int' for i in range(17))}}}, {then}}}",
                "An action can have 16 variables, not 17",
            ),
        ):
            with self.subTest(actions=actions):
                relay = "switches: [relay], " if "relay" in actions else ""
                code, output, _ = esphome(
                    ["config"], f"{BASE}espnow2mqtt_device: {{{relay}actions: [{actions}]}}\n"
                )
                self.assertNotEqual(code, 0, output)
                self.assertIn(said, output)

    def test_an_automatic_key_makes_way_for_an_action(self):
        code, output, main = esphome(
            ["compile", "--only-generate"],
            BASE + "espnow2mqtt_device: {actions: [{action: relay, then: [logger.log: x]}]}\n",
        )
        self.assertEqual(code, 0, output)
        keys = re.findall(r"->add\(\"(\w+)\", \w+\);", main)
        self.assertEqual(keys[-2:], ["relay_2", "relay"])

    def test_actions_count_as_entities(self):
        sensors = ", ".join(f"{{platform: template, name: S{i}}}" for i in range(60))
        actions = ", ".join(f"{{action: a{i}, then: [logger.log: x]}}" for i in range(5))
        chip = BASE.split("\nsensor:")[0]
        code, output, _ = esphome(
            ["config"],
            f"{chip}\nsensor: [{sensors}]\nespnow2mqtt_device: {{actions: [{actions}]}}\n",
        )
        self.assertNotEqual(code, 0)
        self.assertIn("A device can have 64 entities and actions, not 65", output)
        # What the device adds by itself counts too
        actions = actions.replace("{action: a4, then: [logger.log: x]}", "").rstrip(", ")
        text = f"{chip}\nsensor: [{sensors}]\nespnow2mqtt_device: {{live_log: true, actions: [{actions}]}}\n"
        code, output, _ = esphome(["config"], text)
        self.assertNotEqual(code, 0)
        self.assertIn(
            "64 entities and actions, not 65. It adds 1 by itself: Live log. Give 'internal: true'",
            output,
        )
        code, output, _ = esphome(["config"], text.replace("live_log: true", "live_log: false"))
        self.assertEqual(code, 0, output)

    def test_an_action_can_not_have_the_key_of_what_the_device_adds(self):
        code, output, _ = esphome(
            ["config"],
            BASE
            + "espnow2mqtt_device: {live_log: true, actions: [{action: live_log, then: [logger.log: x]}]}\n",
        )
        self.assertNotEqual(code, 0)
        self.assertIn(
            "an entity 'Live log' with the key 'live_log' already. Give this action another name",
            output,
        )


class Events(unittest.TestCase):
    """Events in Home Assistant, as `homeassistant.event` fires them on Wi-Fi."""

    def config(self, event: str) -> str:
        then = f"espnow2mqtt_device.event: {event}"
        return f"{BASE}espnow2mqtt_device:\ninterval: [{{interval: 1h, then: [{then}]}}]\n"

    def test_an_event_is_a_call_with_its_name_in_place_of_the_entity(self):
        data = "{door: front, times: 2, level: !lambda 'return id(humidity).state;'}"
        code, output, main = esphome(
            ["compile", "--only-generate"],
            self.config(f"{{event: esphome.doorbell, data: {data}}}"),
        )
        self.assertEqual(code, 0, output)
        for line in (
            '->set_action(ESPHOME_F("homeassistant.event"));',
            '->set_entity_id(ESPHOME_F("esphome.doorbell"));',
            '->add_json("door", "\\042front\\042");',
            '->add_json("times", "2");',
            '->add_data("level", []() {',
        ):
            self.assertIn(line, main)

    def test_an_event_without_data(self):
        code, output, _ = esphome(["config"], self.config("{event: esphome.doorbell}"))
        self.assertEqual(code, 0, output)

    def test_what_an_event_can_not_be(self):
        for event, said in (
            ("{event: doorbell}", "must look like esphome.doorbell"),
            ("{event: esphome.Door}", "must look like esphome.doorbell"),
            ("{event: esphome.front.door}", "must look like esphome.doorbell"),
            ("{event: state_changed.x}", "starts with 'esphome.'"),
            (f"{{event: esphome.doorbell, data: {{text: {'x' * 200}}}}}", "but only 200 fit"),
            ("{data: {door: front}}", "'event' is a required option"),
        ):
            with self.subTest(event=event):
                code, output, _ = esphome(["config"], self.config(event))
                self.assertNotEqual(code, 0, output)
                self.assertIn(said, output)


class Areas(unittest.TestCase):
    """The `area` of `esphome:`, which Home Assistant suggests for a new device."""

    def main(self, esphome_section: str) -> str:
        config = BASE.replace("{name: test}", esphome_section) + "espnow2mqtt_device:\n"
        self.assertNotEqual(config, BASE + "espnow2mqtt_device:\n")
        code, output, main = esphome(["compile", "--only-generate"], config)
        self.assertEqual(code, 0, output)
        return main

    def test_the_area_of_the_device_reaches_the_code(self):
        self.assertIn('->set_area("Living room");', self.main("{name: test, area: Living room}"))
        # With an id, as for the areas of sub devices
        named = "{name: test, area: {id: hall, name: Hall}}"
        self.assertIn('->set_area("Hall");', self.main(named))

    def test_a_device_without_an_area_says_nothing(self):
        self.assertNotIn("set_area", self.main("{name: test, friendly_name: Panel}"))


class Templates(unittest.TestCase):
    """Templates that Home Assistant fills in, as `data_template` and `variables` on Wi-Fi."""

    def config(self, action: str) -> str:
        return f"{BASE}espnow2mqtt_device:\ninterval: [{{interval: 1h, then: [{action}]}}]\n"

    def call(self, more: str) -> str:
        return self.config(f"espnow2mqtt_device.call: {{action: notify.phone, {more}}}")

    def test_a_call_and_an_event_take_templates_with_their_variables(self):
        more = (
            "data: {title: Air}, "
            "data_template: {message: 'It is {{ now }} %', level: !lambda 'return \"{{ now }}\";', "
            "brightness: 100}, "
            "variables: {now: return id(humidity).state;}"
        )
        for config in (
            self.call(more),
            self.config(f"espnow2mqtt_device.event: {{event: esphome.air, {more}}}"),
        ):
            code, output, main = esphome(["compile", "--only-generate"], config)
            self.assertEqual(code, 0, output)
            for line in (
                '->add_json("title", "\\042Air\\042");',
                '->add_template("message", ESPHOME_F("It is {{ now }} %"));',
                '->add_template("level", []() -> std::string {',
                '->add_template("brightness", ESPHOME_F("100"));',
                # As on Wi-Fi, a variable is code also without !lambda
                '->add_variable("now", []() {',
            ):
                self.assertIn(line, main)

    def test_what_templates_can_not_be(self):
        for more, said in (
            ("variables: {now: return 1;}", "'variables' are for the templates"),
            ("data_template: {entity_id: 'light.{{ x }}'}", "can't say what the action is for"),
            ("data_template: {area_id: '{{ x }}'}", "can't say what the action is for"),
            ("data: {message: a}, data_template: {message: '{{ x }}'}", "'message' is under"),
            ("data_template: {a: b}, variables: {the-room: return 1;}", "the-room"),
            (f"data_template: {{message: '{'x' * 180}'}}", "but only 200 fit"),
            (
                f"data: {{title: {'x' * 100}}}, data_template: {{message: {'x' * 80}}}",
                "but only 200 fit",
            ),
        ):
            with self.subTest(more=more):
                code, output, _ = esphome(["config"], self.call(more))
                self.assertNotEqual(code, 0, output)
                self.assertIn(said, output)


class Cameras(unittest.TestCase):
    CAMERA = """
psram:
esp32_camera:
  id: cam
  name: Meter
  external_clock: {pin: 0}
  i2c_pins: {sda: 26, scl: 27}
  data_pins: [5, 18, 19, 21, 36, 39, 34, 35]
  vsync_pin: 25
  href_pin: 23
  pixel_clock_pin: 22
"""
    CONFIG = BASE.replace("variant: esp32c3", "variant: esp32") + CAMERA

    def test_with_and_without_a_list(self):
        send = "interval: {interval: 1h, then: {espnow2mqtt_device.send_picture: cam}}\n"
        for device, key in (("", "cam"), (" {cameras: {id: cam, key: water}}", "water")):
            with self.subTest(key):
                code, output, main = esphome(
                    ["compile", "--only-generate"],
                    self.CONFIG + send + f"espnow2mqtt_device:{device}\n",
                )
                self.assertEqual(code, 0, output)
                self.assertIn(f'->add("{key}", cam);', main)
                self.assertIn("->set_camera(cam);", main)

    def test_only_a_camera_sends_pictures(self):
        send = "interval: {interval: 1h, then: {espnow2mqtt_device.send_picture: relay}}\n"
        code, output, _ = esphome(["config"], self.CONFIG + send + "espnow2mqtt_device:\n")
        self.assertNotEqual(code, 0)
        self.assertIn("relay", output)


class Robots(unittest.TestCase):
    def refuse(self, robots: str, reason: str) -> None:
        code, output, _ = esphome(["config"], BASE + f"espnow2mqtt_device: {{{robots}}}")
        self.assertNotEqual(code, 0)
        self.assertIn(reason, output)

    def test_one_task_is_enough(self):
        action = "start_action: [logger.log: go]"
        code, output, _ = esphome(
            ["config"],
            BASE
            + "espnow2mqtt_device: "
            + f"{{vacuums: {{id: v, name: V, {action}}}, lawn_mowers: {{id: m, name: M, {action}}}}}",
        )
        self.assertEqual(code, 0, output)

    def test_a_robot_must_do_something(self):
        self.refuse("vacuums: {id: v, name: V}", "at least one of")
        self.refuse("lawn_mowers: {id: m, name: M}", "at least one of")

    def test_a_lawn_mower_does_not_clean(self):
        self.refuse(
            "lawn_mowers: {id: m, name: M, clean_spot_action: [logger.log: go]}",
            "clean_spot_action",
        )
        self.refuse(
            "lawn_mowers: {id: m, name: M, start_action: "
            "[espnow2mqtt_device.lawn_mower_state: {id: m, state: cleaning}]}",
            "Unknown value 'cleaning'",
        )

    def test_a_fan_speed_is_no_command(self):
        speeds = "start_action: [logger.log: go], fan_speed_action: [logger.log: fast]"
        self.refuse(
            f"vacuums: {{id: v, name: V, {speeds}, fan_speeds: [Quiet, DOCK]}}",
            "'DOCK' can't be a fan speed",
        )
        self.refuse(f"vacuums: {{id: v, name: V, {speeds}}}", "fan_speeds")


class HomeAssistantStates(unittest.TestCase):
    """Sensors of the platform espnow2mqtt_device, which follow a state of Home Assistant."""

    STATES = """
  - {platform: espnow2mqtt_device, id: outside, entity_id: sensor.outside}
  - {platform: espnow2mqtt_device, id: brightness, entity_id: light.desk, attribute: brightness}
binary_sensor:
  - {platform: espnow2mqtt_device, id: door, entity_id: binary_sensor.door, name: Door}
text_sensor:
  - {platform: espnow2mqtt_device, id: weather, entity_id: weather.home, name: Weather, internal: false}
"""

    # After the sensors of BASE
    CONFIG = (
        BASE.replace("switch:", STATES.strip("\n") + "\nswitch:")
        + "espnow2mqtt_device: {id: bridge}"
    )
    ALONE = (
        BASE.split("sensor:")[0]
        + "sensor:"
        + STATES.split("binary_sensor:")[0]
        + "espnow2mqtt_device:"
    )

    def test_they_ask_the_bridge(self):
        config = self.CONFIG
        code, output, main = esphome(["compile", "--only-generate"], config)
        self.assertEqual(code, 0, output)
        for watch in (
            '"sensor.outside", outside',
            '"light.desk#brightness", brightness',
            '"binary_sensor.door", door',
            '"weather.home", weather',
        ):
            self.assertIn(f"bridge->add_watch({watch});", main)

    def test_they_stay_on_the_device_unless_the_yaml_says_so(self):
        _, _, main = esphome(["compile", "--only-generate"], self.CONFIG)
        added = re.findall(r'bridge->add\("\w+", (\w+)\);', main)
        self.assertEqual(added, ["Temperature", "humidity", "long_" * 7, "weather", "relay"])

    def test_a_device_that_only_reads_has_something_to_do(self):
        code, output, _ = esphome(["config"], self.ALONE)
        self.assertEqual(code, 0, output)
        self.assertNotIn("Nothing on this device has a 'name'", output)

    def test_bad_paths(self):
        for state, reason in (
            ("entity_id: light", "must look like light.desk"),
            ("entity_id: light.desk, attribute: Brightness", "can't be watched"),
            ("attribute: brightness", "'entity_id' is a required option"),
        ):
            with self.subTest(state):
                sensor = f"sensor: [{{platform: espnow2mqtt_device, id: it, {state}}}]\n"
                code, output, _ = esphome(
                    ["config"], BASE.split("sensor:")[0] + sensor + "espnow2mqtt_device:"
                )
                self.assertNotEqual(code, 0, "it was accepted")
                self.assertIn(reason, output)

    def test_all_of_them_fit_into_one_packet(self):
        def config(count: int) -> str:
            # Each takes 23 bytes, and a packet has room for 207
            sensors = "".join(
                f"  - {{platform: espnow2mqtt_device, id: s{n}, entity_id: sensor.living_room_{n:03}}}\n"
                for n in range(count)
            )
            watch = "{entity_id: sensor.living_room_000, on_value: []}"  # counts once
            return (
                BASE.split("sensor:")[0]
                + "sensor:\n"
                + sensors
                + f"espnow2mqtt_device: {{watch: [{watch}]}}"
            )

        code, output, _ = esphome(["config"], config(9))
        self.assertEqual(code, 0, output)
        code, output, _ = esphome(["config"], config(10))
        self.assertNotEqual(code, 0, "it was accepted")
        self.assertIn("reads 10 states of Home Assistant, and their names take 230 bytes", output)

    def test_the_clock_of_the_bridge_counts_too(self):
        text = BASE.split("sensor:")[0] + "time: [{platform: espnow2mqtt_device}]\n"
        watches = ", ".join(
            f"{{entity_id: sensor.living_room_{n:03}, on_value: []}}" for n in range(9)
        )
        code, output, _ = esphome(["config"], text + f"espnow2mqtt_device: {{watch: [{watches}]}}")
        self.assertNotEqual(code, 0, "it was accepted")
        self.assertIn("reads 10 states", output)


class HomeAssistantControls(unittest.TestCase):
    """Switches and the like of the platform espnow2mqtt_device, which set something in Home Assistant."""

    START = BASE.split("sensor:")[0]
    CONTROLS = """
switch:
  - {platform: espnow2mqtt_device, id: desk, entity_id: light.desk}
number:
  - {platform: espnow2mqtt_device, id: target, entity_id: input_number.target}
  - {platform: espnow2mqtt_device, id: volume, entity_id: number.volume, min_value: 0, max_value: 10, step: 0.5}
select:
  - {platform: espnow2mqtt_device, id: mode, entity_id: input_select.mode, options: [Day, Night]}
button:
  - {platform: espnow2mqtt_device, id: bell, entity_id: input_button.bell}
  - {platform: espnow2mqtt_device, id: movie, entity_id: scene.movie}
text:
  - {platform: espnow2mqtt_device, id: note, entity_id: input_text.note}
"""

    @classmethod
    def setUpClass(cls):
        config = cls.START + cls.CONTROLS + "espnow2mqtt_device: {id: bridge}"
        code, cls.output, cls.main = esphome(["compile", "--only-generate"], config)
        if code != 0:
            raise AssertionError(cls.output)

    def test_each_has_its_action(self):
        actions = dict(re.findall(r'(\w+)->set_action\("([\w.]+)"\);', self.main))
        self.assertEqual(
            actions,
            {
                "target": "input_number.set_value",
                "volume": "number.set_value",
                "mode": "input_select.select_option",
                "bell": "input_button.press",
                "movie": "scene.turn_on",
                "note": "input_text.set_value",
            },
        )
        for name, entity in (("desk", "light.desk"), ("bell", "input_button.bell")):
            self.assertIn(f'{name}->set_entity_id("{entity}");', self.main)
            self.assertIn(f"{name}->set_parent(bridge);", self.main)

    def test_all_but_a_button_show_the_state(self):
        watched = re.findall(r'bridge->add_watch\("([\w.]+)", (\w+)\);', self.main)
        self.assertEqual(
            watched,
            [
                ("light.desk", "desk"),
                ("input_number.target", "target"),
                ("number.volume", "volume"),
                ("input_select.mode", "mode"),
                ("input_text.note", "note"),
            ],
        )

    def test_they_stay_on_the_device(self):
        self.assertNotIn("bridge->add(", self.main)
        self.assertNotIn("Nothing on this device has a 'name'", self.output)

    def test_a_number_without_a_range_takes_any_value(self):
        ranges = re.findall(r"number_range\w*\[\] PROGMEM = \{\{(.*?)\}\};", self.main)
        self.assertEqual(ranges, ["NAN, NAN, NAN", "0.0f, 10.0f, 0.5f"])

    def test_a_button_alone_is_something_to_do(self):
        button = (
            "button: [{platform: espnow2mqtt_device, id: bell, entity_id: input_button.bell}]\n"
        )
        code, output, _ = esphome(["config"], self.START + button + "espnow2mqtt_device:")
        self.assertEqual(code, 0, output)
        self.assertNotIn("Nothing on this device has a 'name'", output)

    def test_other_kinds_of_entities_are_refused(self):
        for domain, entity, takes in (
            ("switch", "cover.blind", "It takes automation, fan,"),
            ("number", "sensor.outside", "It takes input_number or number"),
            ("select", "light.desk, options: [a]", "It takes input_select or select"),
            ("button", "light.desk", "It takes button, input_button, scene or script"),
            ("text", "sensor.outside", "It takes input_text or text"),
            ("switch", "Light.Desk", "must look like light.desk"),
        ):
            with self.subTest(domain=domain, entity=entity):
                control = (
                    f"{domain}: [{{platform: espnow2mqtt_device, id: it, entity_id: {entity}}}]\n"
                )
                code, output, _ = esphome(["config"], self.START + control + "espnow2mqtt_device:")
                self.assertNotEqual(code, 0, "it was accepted")
                self.assertIn(takes, output)

    def test_a_number_that_home_assistant_shows_needs_a_range(self):
        number = "{platform: espnow2mqtt_device, id: it, name: It, internal: false, entity_id: number.volume%s}"
        for more, accepted in (("", False), (", min_value: 0, max_value: 10, step: 1", True)):
            config = self.START + f"number: [{number % more}]\n" + "espnow2mqtt_device:"
            code, output, _ = esphome(["config"], config)
            self.assertEqual(code == 0, accepted, output)
            self.assertEqual(
                "needs its 'min_value', 'max_value' and 'step'" in output, not accepted
            )

    def test_a_select_needs_its_options(self):
        select = "select: [{platform: espnow2mqtt_device, id: it, entity_id: select.mode}]\n"
        code, output, _ = esphome(["config"], self.START + select + "espnow2mqtt_device:")
        self.assertNotEqual(code, 0, "it was accepted")
        self.assertIn("'options' is a required option", output)

    def test_a_select_has_at_most_255_options(self):
        for count, accepted in ((255, True), (256, False)):
            select = (
                "select: [{platform: template, id: it, name: It, optimistic: true, "
                f"options: {[str(n) for n in range(count)]}}}]\n"
            )
            code, output, _ = esphome(["config"], self.START + select + "espnow2mqtt_device:")
            self.assertEqual(code == 0, accepted, output)
            self.assertEqual(
                "'It' has 256 options, but a device can send only 255" in output, not accepted
            )

    def test_their_states_take_room_in_the_packet(self):
        switches = "".join(
            f"  - {{platform: espnow2mqtt_device, id: s{n}, entity_id: switch.living_room_{n:03}}}\n"
            for n in range(10)
        )
        code, output, _ = esphome(
            ["config"], self.START + "switch:\n" + switches + "espnow2mqtt_device:"
        )
        self.assertNotEqual(code, 0, "it was accepted")
        self.assertIn("reads 10 states of Home Assistant", output)


class Generated(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        code, output, cls.main = esphome(
            ["compile", "--only-generate"],
            BASE
            + """
deep_sleep: {run_duration: 10s, sleep_duration: 1min}
espnow2mqtt_device:
  id: bridge
  pairing_code: kitchen
  expire_after: 2h
  sleep_when_delivered: true
  sleep_switch: relay
  relay_switch: relay
  updates: {product: garden, build: 3, version: "1.10", public_key: """
            + PUBLIC_KEY
            + """}
  on_connect: [logger.log: there]
  on_disconnect:
    - if: {condition: {not: {espnow2mqtt_device.connected: }}, then: [logger.log: gone]}
  switches: relay
  sensors:
    - Temperature
    - {id: humidity, key: old_name, optional: true}
  watch:
    - {entity_id: sun.sun, on_value: [logger.log: sun]}
    - {entity_id: light.desk, attribute: brightness, on_value: [logger.log: {format: "%s", args: [x.c_str()]}]}
interval:
  - interval: 1min
    then:
      - espnow2mqtt_device.pair:
      - espnow2mqtt_device.call:
          action: light.turn_on
          entity_id: light.desk
          data:
            transition: 1.5
            flash: "yes"
            rgb_color: [255, 0, 0]
            force: true
            brightness: !lambda return id(humidity).state;
      - espnow2mqtt_device.tag_scanned: 04-A2-B3
""",
        )
        if code != 0:
            raise AssertionError(output)

    def has(self, *lines: str) -> None:
        for line in lines:
            if line not in self.main:
                self.fail(f"main.cpp has no {line}")

    def test_options(self):
        self.has(
            'bridge->set_pairing_code("kitchen");',
            "bridge->set_expire_after(7200);",
            "bridge->set_deep_sleep(deep_sleep_deepsleepcomponent_id, 60000);",
            "bridge->set_sleep_when_delivered(true);",
            "bridge->set_sleep_switch(relay);",
            "bridge->set_relay_switch(relay);",
        )

    def test_updates(self):
        self.has(
            'static const e2m::Updates espnow2mqtt_updates = {"e2m-firmware-1", "garden", "1.10", '
            f'"{PUBLIC_KEY}", 3u}};',
            "bridge->set_updates(&espnow2mqtt_updates);",
        )

    def test_updates_with_only_the_key(self):
        text = BASE.replace("name: test}", "name: garden-sensor-2}")
        config = f"espnow2mqtt_device: {{updates: {{public_key: {PUBLIC_KEY!r}}}}}"
        before = int(time.time())
        code, output, main = esphome(["compile", "--only-generate"], text + config)
        self.assertEqual(code, 0, output)
        product, version, build = re.search(
            r'espnow2mqtt_updates = {"e2m-firmware-1", "(.*?)", "(.*?)", ".*?", (\d+)u};', main
        ).groups()
        self.assertEqual((product, version), ("garden_sensor_2", ""))
        self.assertTrue(before <= int(build) <= time.time())

    def test_keys_come_from_ids(self):
        added = re.findall(r'bridge->add\("(\w+)", (\w+)\);', self.main)
        self.assertEqual(
            added, [("temperature", "Temperature"), ("old_name", "humidity"), ("relay", "relay")]
        )

    def test_an_optional_entity(self):
        self.assertEqual(
            re.findall(r'add\("(\w+)", \w+\);\s*bridge->make_optional\(\);', self.main),
            ["old_name"],
        )

    def test_paths(self):
        self.has('bridge->add_watch("sun.sun", ', 'bridge->add_watch("light.desk#brightness", ')

    def test_automations_for_the_connection(self):
        self.has(
            "bridge->set_on_connect(trigger",
            "bridge->set_on_disconnect(trigger",
            "ConnectedCondition<>",
        )

    def test_a_scanned_tag_makes_a_scanner(self):
        self.has("bridge->set_scans_tags(true);", "->set_tag(")

    def test_data_keeps_its_types(self):
        self.has(
            '->add_json("transition", "1.5");',
            '->add_json("flash", "\\042yes\\042");',
            '->add_json("rgb_color", "[255,0,0]");',
            '->add_json("force", "true");',
            '->add_data("brightness", []()',
        )


if __name__ == "__main__":
    unittest.main()
