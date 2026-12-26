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
            (urljoin(f"bridge/{name}", b["ota"]["path"]), b["ota"]["md5"]) for b in manifest["builds"]
        ]

    def test_an_update_stays_available_after_the_next_release(self):
        old, new = self.release("v1.0.0"), self.release("v1.1.0")
        before, after = self.site(old), self.site(new, old)
        for name in ("manifest.json", "manifest-uart.json", "manifest-usb.json", "manifest-usb-uart.json"):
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

    def test_a_signed_firmware_for_the_sensors(self):
        release = self.release("v1.0.0")
        self.assertNotIn("signed", (self.site(release) / "sensor/manifest.json").read_text())
        release = self.release("v1.1.0")
        (release / firmware.SIGNED).write_text(json.dumps({"esp32c3": "abc"}))
        site = self.site(release)
        builds = json.loads((site / "sensor/manifest.json").read_text())["builds"]
        signed = {b["chipFamily"]: b["ota"] for b in builds if "signed" in b["ota"]}
        self.assertEqual(list(signed), ["ESP32-C3"])
        self.assertEqual(signed["ESP32-C3"]["signed"], "abc")
        file = site / "sensor" / signed["ESP32-C3"]["path"]
        self.assertEqual(file.read_text(), "v1.1.0 sensor-esp32c3 ota")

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
