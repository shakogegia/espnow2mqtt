"""How tools/version.py sees whether a release has something new for devices."""

from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import version  # noqa: E402

SOURCES = ROOT / version.LIBRARY / "espnow2mqtt"
PROTOCOL = f"{version.LIBRARY}/espnow2mqtt/protocol.h"


class ChangesDevices(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.git("init", "-q")
        self.write(PROTOCOL, 'kLibraryVersion[] = "0.1.0";\n\n\n\n\n\nint a;\n')
        self.write("firmware/sensor.yaml", "a: 1\n")
        self.git("add", ".")
        self.git("-c", "user.name=a", "-c", "user.email=a@example.com", "commit", "-qm", "a")
        self.git("tag", "v0.1.0")

    def git(self, *args):
        subprocess.run(["git", *args], cwd=self.root, check=True)

    def write(self, name, text):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        self.git("add", ".")

    def changed(self):
        return version.changes_devices("0.1.0", self.root)

    def test_nothing_new(self):
        self.write(PROTOCOL, 'kLibraryVersion[] = "0.2.0";\n\n\n\n\n\nint a;\n')
        for name in ("bridge.cpp", "bridge_links.cpp", "discovery.h", "usb_link.cpp"):
            self.write(f"{version.LIBRARY}/espnow2mqtt/{name}", "int b;\n")
        self.write("components/espnow2mqtt/bridge.cpp", "int b;\n")
        self.write("firmware/bridge.yaml", "b: 1\n")
        self.write("docs/a.md", "a\n")
        self.assertFalse(self.changed())

    def test_something_new(self):
        for name, text in (
            (PROTOCOL, 'kLibraryVersion[] = "0.2.0";\n\n\n\n\n\nint b;\n'),
            (f"{version.LIBRARY}/espnow2mqtt/new.cpp", "int b;\n"),
            ("components/espnow2mqtt_device/time/new.h", "int b;\n"),
            ("firmware/sensor.yaml", "b: 1\n"),
        ):
            with self.subTest(name):
                self.write(name, text)
                self.assertTrue(self.changed())
                self.git("reset", "-q", "--hard")

    def test_no_device_uses_the_files_of_the_bridge(self):
        bridge = {path for name in version.BRIDGE_ONLY for path in SOURCES.glob(name)}
        self.assertGreater(len(bridge), 10)
        component = ROOT / "components/espnow2mqtt_device"
        left = [*component.rglob("*.h"), *component.rglob("*.cpp"), *SOURCES.glob("*_device.cpp")]
        used = set()
        while left:
            path = left.pop()
            if path in used or not path.exists():
                continue
            used.add(path)
            for name in re.findall(r'#include [<"](?:espnow2mqtt/)?(\w+\.h)[">]', path.read_text()):
                left += [SOURCES / name, (SOURCES / name).with_suffix(".cpp")]
        self.assertGreater(len(used), 30)
        self.assertEqual(used & bridge, set())

    def test_the_integration_has_the_version(self):
        text = (ROOT / version.DEVICE_VERSION).read_text()
        found = re.findall(rf'(?m)^DEVICE_VERSION: Final = "({version.VERSION})"$', text)
        self.assertEqual(len(found), 1)


if __name__ == "__main__":
    unittest.main()
