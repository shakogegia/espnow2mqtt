"""Which jobs tools/ci_jobs.py picks for a change.

python3 test/tools/test_ci_jobs.py
"""

import ast
from pathlib import Path
import re
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import ci_jobs  # noqa: E402
from firmware import BUILDS  # noqa: E402

LIBRARY = ["lib/espnow2mqtt/src/espnow2mqtt/protocol.cpp"]


def targets(jobs, files, main=False):
    return [row["target"] for row in ci_jobs.pick(jobs, files, main)]


def builds(files, main=False, release=False):
    return [
        build
        for row in ci_jobs.pick_installer(files, main, release)
        for build in row["builds"].split()
    ]


class Jobs(unittest.TestCase):
    def test_a_change_to_the_guides_runs_nothing(self):
        files = ["docs/index.md", "README.md"]
        self.assertEqual(targets(ci_jobs.TESTS, files), [])
        self.assertEqual(targets(ci_jobs.FIRMWARE, files, main=True), [])
        self.assertEqual(builds(files, main=True), [])

    def test_a_guide_with_examples_runs_the_test_that_reads_it(self):
        test = (ROOT / "test/esphome/test_guides.py").read_text()
        guides = re.search(r"^GUIDES = (\(.*?\))$", test, re.MULTILINE)[1]
        for guide in ast.literal_eval(guides):
            with self.subTest(guide):
                self.assertEqual(targets(ci_jobs.TESTS, [f"docs/{guide}.md"]), ["test-yaml"])

    def test_the_small_tests_run_as_one_job(self):
        rows = ci_jobs.pick(ci_jobs.TESTS, LIBRARY, False)
        self.assertEqual(
            rows[0]["target"],
            "test bridge-sim device-sim test-entities test-versions test-esp8266-flash",
        )
        self.assertEqual(rows[0]["pip"], "cryptography")
        self.assertEqual(rows[0]["venv"], "esphome")
        self.assertEqual([row["target"] for row in rows[1:]], ["test-ha"])
        # Only the ones that the change can affect
        self.assertEqual(
            targets(ci_jobs.TESTS, ["test/versions/sides.h"]), ["bridge-sim test-versions"]
        )

    def test_a_job_names_what_it_installs(self):
        rows = {
            row["target"]: row for row in ci_jobs.pick(ci_jobs.TESTS + ci_jobs.FIRMWARE, None, True)
        }
        self.assertEqual(rows["test-ha"]["apt"], "mosquitto")
        self.assertEqual(rows["test-ha"]["venv"], "ha")
        self.assertEqual(rows["test-page"]["venv"], "page")
        self.assertEqual(rows["test-enclosure"]["apt"], "openscad")
        self.assertEqual(rows["test-esp8266"]["apt"], "qemu-system-misc")
        self.assertEqual(rows["bridge"]["venv"], "esphome")
        self.assertEqual(rows["esphome-esp8266"]["venv"], "esphome")
        self.assertEqual(rows["target"]["venv"], "")
        for row in rows.values():
            self.assertEqual(bool(row["venv"]), bool(row["venv_key"]), row)
            self.assertTrue(row["venv_key"].startswith(row["venv"]))

    def test_a_branch_builds_one_chip_and_main_all_of_them(self):
        branch = targets(ci_jobs.FIRMWARE, LIBRARY)
        main = targets(ci_jobs.FIRMWARE, LIBRARY, main=True)
        self.assertIn("bridge-usb CHIP=esp32c3", branch)
        self.assertNotIn("bridge CHIP=esp32s3", branch)
        self.assertIn("bridge CHIP=esp32s3", main)
        self.assertEqual(len(main), len(ci_jobs.FIRMWARE))

    def test_a_branch_builds_the_installer_firmware_that_only_its_change_affects(self):
        self.assertEqual(builds(LIBRARY), ["bridge-esp32c3"])
        self.assertEqual(builds(["components/espnow2mqtt/espnow2mqtt.cpp"]), ["bridge-esp32c3"])
        self.assertEqual(
            builds(["components/espnow2mqtt_device/espnow2mqtt_device.cpp"]),
            ["sensor-esp32c3", "sensor-esp8266"],
        )
        self.assertEqual(
            builds(["firmware/bridge-usb-uart.yaml"]), ["bridge-esp32c3", "bridge-usb-esp32c3-uart"]
        )
        self.assertEqual(
            builds(["firmware/test-device-esp8266.yaml"]), ["bridge-esp32c3", "test-device-esp8266"]
        )
        self.assertEqual(builds(["custom_components/espnow2mqtt/hub.py"]), [])
        # The tool builds all of them
        self.assertEqual(len(builds(["tools/firmware.py"])), 8)

    def test_main_builds_a_bridge_for_each_chip_and_one_of_each_other_config(self):
        on_main = builds(LIBRARY, main=True)
        self.assertEqual(len(on_main), 15)
        self.assertEqual(len([name for name in on_main if name.startswith("bridge-esp32")]), 9)
        self.assertEqual(
            builds(["components/espnow2mqtt_device/espnow2mqtt_device.cpp"], main=True),
            ["sensor-esp32c3", "test-device-esp32c3", "sensor-esp8266", "test-device-esp8266"],
        )
        for installer in ci_jobs.INSTALLERS:
            self.assertIn(installer.build, BUILDS)

    def test_a_new_version_builds_every_firmware_once(self):
        rows = ci_jobs.pick_installer(None, True, True)
        self.assertEqual(sorted(builds(None, main=True, release=True)), sorted(BUILDS))
        self.assertEqual(len(rows), 9)
        for row in rows:
            self.assertEqual({BUILDS[name].chip for name in row["builds"].split()}, {row["chip"]})
            self.assertEqual(
                row["tools"], "esphome-esp8266" if row["chip"] == "esp8266" else "esphome"
            )
        self.assertEqual(len(ci_jobs.pick(ci_jobs.FIRMWARE, None, True)), len(ci_jobs.FIRMWARE))
        self.assertEqual(len(ci_jobs.pick(ci_jobs.TESTS, None, True)), 5)

    def test_a_change_to_the_jobs_runs_all_of_them(self):
        for file in (".github/workflows/ci.yml", "tools/ci_jobs.py"):
            self.assertEqual(len(targets(ci_jobs.FIRMWARE, [file])), len(ci_jobs.FIRMWARE))
            self.assertEqual(len(targets(ci_jobs.TESTS, [file])), 5)
            self.assertEqual(len(builds([file])), 15)
        # The Makefile can break any job, but a branch still builds one chip
        self.assertIn("test-enclosure", targets(ci_jobs.TESTS, ["Makefile"]))
        self.assertEqual(len(builds(["Makefile"])), 8)

    def test_the_key_of_a_cache_changes_with_what_it_holds(self):
        self.assertRegex(ci_jobs.venv_key("esphome"), r"^esphome-[0-9a-f]{16}$")
        self.assertNotEqual(ci_jobs.venv_key("ha")[3:], ci_jobs.venv_key("page")[5:])
        self.assertRegex(ci_jobs.tools_key(), r"^[0-9a-f]{16}$")
        self.assertRegex(ci_jobs.objects_key(), r"^[0-9a-f]{16}$")
        self.assertNotEqual(ci_jobs.objects_key(), ci_jobs.tools_key())

    def test_only_what_changes_esp_idf_starts_a_new_cache_of_objects(self):
        with TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "firmware").mkdir()
            (root / "components").mkdir()
            (root / "Makefile").write_text("ESPHOME_VERSION := 2026.12.2\n")
            config, component = root / "firmware" / "bridge.yaml", root / "components" / "part.py"
            config.write_text("esp32:\n")
            component.write_text('add_idf_sdkconfig_option("CONFIG_A", True)\n')
            with patch.object(ci_jobs, "ROOT", root):
                first = ci_jobs.objects_key()
                component.write_text('x = 1\nadd_idf_sdkconfig_option("CONFIG_A", True)\n')
                self.assertEqual(ci_jobs.objects_key(), first)
                component.write_text('add_idf_sdkconfig_option("CONFIG_A", False)\n')
                self.assertNotEqual(ci_jobs.objects_key(), first)


if __name__ == "__main__":
    unittest.main()
