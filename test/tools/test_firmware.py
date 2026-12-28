"""Where tools/firmware.py puts the files of the releases on the website."""

import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest
from urllib.parse import urljoin

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import firmware  # noqa: E402


class SiteTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def release(self, tag):
        folder = self.folder / tag
        folder.mkdir()
        for build in firmware.BUILDS.values():
            for kind in ("factory", "ota"):
                (folder / build.file(kind)).write_text(f"{tag} {build.name} {kind}")
        firmware.write_manifests(folder)
        return folder

    def site(self, *releases):
        out = self.folder / f"site-{releases[0].name}"
        firmware.write_site(out, list(releases))
        return out

    def updates(self, site, name="manifest.json"):
        """What a bridge remembers of a manifest: the file and its checksum."""
        manifest = json.loads((site / "bridge" / name).read_text())
        return [
            (urljoin(f"bridge/{name}", b["ota"]["path"]), b["ota"]["md5"])
            for b in manifest["builds"]
        ]

    def test_an_update_stays_available_after_the_next_release(self):
        old, new = self.release("v1.0.0"), self.release("v1.1.0")
        before, after = self.site(old), self.site(new, old)
        for name in (
            "manifest.json",
            "manifest-uart.json",
            "manifest-usb.json",
            "manifest-usb-uart.json",
            "manifest-ethernet-wt32-eth01.json",
        ):
            known, now = self.updates(before, name), self.updates(after, name)
            self.assertTrue(set(known).isdisjoint(now))
            for path, md5 in known + now:
                data = (after / path).read_bytes()
                self.assertEqual(hashlib.md5(data).hexdigest(), md5)

    def test_every_installer_has_its_files(self):
        site = self.site(self.release("v1.0.0"))
        for product in ("bridge", "sensor", "test-device"):
            manifest = json.loads((site / product / "manifest.json").read_text())
            for build in manifest["builds"]:
                self.assertTrue((site / product / build["parts"][0]["path"]).is_file())

    def test_the_manifests_describe_the_builds(self):
        folder = self.release("v1.0.0")

        def builds(name):
            return json.loads((folder / name).read_text())["builds"]

        def serial(name):
            return [build.get("serialType") for build in builds(name)]

        self.assertEqual(len(builds("manifest.json")), 14)
        self.assertEqual(len(builds("manifest-usb.json")), 14)
        # An updating bridge takes the first build for its chip
        s3 = [b.get("serialType") for b in builds("manifest.json") if b["chipFamily"] == "ESP32-S3"]
        self.assertEqual(s3, ["cdc", "uart"])
        self.assertEqual(serial("manifest-uart.json"), ["uart"] * 6)
        self.assertEqual(serial("manifest-usb-uart.json"), ["uart"] * 6)
        # Another board with the same chip has other pins
        for board, chip in firmware.ETHERNET_BOARDS.items():
            (only,) = builds(f"manifest-ethernet-{board}.json")
            self.assertEqual(only["chipFamily"], firmware.CHIPS[chip])
            self.assertIn(board, only["parts"][0]["path"])
        self.assertEqual(len(builds("manifest-test-device.json")), 9)
        self.assertEqual(len(builds("manifest-sensor.json")), 9)
        # The ESP8266 can be a device, but not the bridge
        for name in ("manifest.json", "manifest-usb.json"):
            self.assertNotIn("ESP8266", [build["chipFamily"] for build in builds(name)])
        self.assertIn("ESP8266", [build["chipFamily"] for build in builds("manifest-sensor.json")])

    def test_the_boards_with_a_network_socket(self):
        """The page offers all of them, and an update is for the same board again."""
        page = (ROOT / "docs/ethernet-browser.md").read_text()
        for board, chip in firmware.ETHERNET_BOARDS.items():
            config = (ROOT / f"firmware/bridge-ethernet-{board}.yaml").read_text()
            self.assertIn(f"/firmware/bridge/manifest-ethernet-{board}.json\n", config)
            self.assertIn(f"  chip: {chip}\n", config)
            self.assertIn(f"'{board}'", page)

    def test_a_release_from_before_the_usb_bridge(self):
        old = self.release("v0.1.0")
        for file in [*old.glob("*usb*"), *old.glob("*sensor*")]:
            file.unlink()
        site = self.site(old)
        self.assertTrue(self.updates(site))
        self.assertFalse((site / "bridge/manifest-usb.json").exists())
        self.assertFalse((site / "sensor").exists())


if __name__ == "__main__":
    unittest.main()
