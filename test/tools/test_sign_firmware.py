"""What tools/sign_firmware.py puts behind the firmware of the bridge, and what it refuses."""

import base64
import contextlib
import io
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import sign_firmware as tool  # noqa: E402


def make_image(text: bytes = b"code") -> bytes:
    """An image with two segments, a checksum and a SHA-256, which nobody checks here."""
    head = bytes([tool.IMAGE_MAGIC, 2]) + bytes(21) + b"\x01"
    for data in (text.ljust(40, b"."), b"data"):
        head += struct.pack("<II", 0x3C000020, len(data)) + data
    return head.ljust((len(head) + 16) & ~15, b"\0") + bytes(32)


class Signing(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.keys = [
            tool.openssl("ecparam", "-name", "prime256v1", "-genkey", "-noout") for _ in range(3)
        ]
        self.public = [tool.public_key(key) for key in self.keys]
        # One build for each kind of bridge is enough
        names = ("bridge-esp32c3", "bridge-usb-esp32", "bridge-ethernet-wt32-eth01", "sensor-esp32")
        self.replace("BUILDS", {name: tool.BUILDS[name] for name in names})
        self.trust(self.public[:2])
        for build in tool.BUILDS.values():
            image = make_image(build.name.encode())
            (self.folder / build.file("ota")).write_bytes(image)
            (self.folder / build.file("factory")).write_bytes(b"bootloader" + image)

    def replace(self, name, value):
        patch = mock.patch.object(tool, name, value)
        patch.start()
        self.addCleanup(patch.stop)

    def trust(self, keys, **released):
        self.replace("trusted_keys", lambda: keys)
        self.replace("released_keys", lambda: released)

    def run_tool(self, action, key=None):
        """Return what it says, and if it fails."""
        out = io.StringIO()
        variable = {tool.VARIABLE: self.keys[key].decode()} if key is not None else {}
        with (
            mock.patch.dict(os.environ, variable, clear=False),
            contextlib.redirect_stdout(out),
        ):
            try:
                action(self.folder)
            except SystemExit as stop:
                return str(stop.code), True
        return out.getvalue(), False

    def sign(self, key=0):
        text, failed = self.run_tool(tool.sign, key)
        for private in self.keys:
            for line in private.decode().splitlines()[1:-1]:
                self.assertNotIn(line, text)
        return text, failed

    def file(self, name, kind="ota"):
        return self.folder / tool.BUILDS[name].file(kind)

    def test_the_signature_is_behind_the_image(self):
        before = self.file("bridge-esp32c3").read_bytes()
        self.assertEqual(tool.image_size(before), len(before))
        self.assertFalse(self.sign()[1])
        after = self.file("bridge-esp32c3").read_bytes()
        self.assertTrue(after.startswith(before))
        self.assertEqual(tool.image_size(after), len(before))
        self.assertEqual(after[len(before)], len(after) - len(before) - 1)
        self.assertLessEqual(len(after) - len(before), 201)
        self.assertTrue(self.file("bridge-esp32c3", "factory").read_bytes().endswith(after))
        self.assertFalse(self.run_tool(tool.check_folder)[1])
        # A device has a key of its owner
        self.assertEqual(self.file("sensor-esp32").read_bytes(), make_image(b"sensor-esp32"))

    def test_the_spare_key_signs_only_after_it_becomes_the_first_one(self):
        self.assertIn("has the spare key", self.sign(1)[0])
        self.assertTrue(self.run_tool(tool.check_folder)[1])
        self.trust(self.public[1:], v1=self.public[:2])
        self.assertFalse(self.sign(1)[1])
        self.assertFalse(self.run_tool(tool.check_folder)[1])

    def test_without_public_keys_nothing_changes(self):
        self.trust([])
        before = self.file("bridge-esp32c3").read_bytes()
        self.assertFalse(self.run_tool(tool.sign)[1])
        self.assertFalse(self.run_tool(tool.check_folder)[1])
        self.assertEqual(self.file("bridge-esp32c3").read_bytes(), before)

    def test_a_release_never_goes_out_with_a_signature_that_bridges_refuse(self):
        before = self.file("bridge-esp32c3").read_bytes()
        self.assertIn("is empty", self.run_tool(tool.sign)[0])
        self.assertIn("is not in components/", self.sign(2)[0])
        # Bridges with 0.44.0 would need a cable
        released = {"v1": self.public[:2], "v2": self.public[1:]}
        self.trust([self.public[2], self.public[1]], **released)
        text, failed = self.sign(2)
        self.assertTrue(failed)
        self.assertIn("Bridges with v1 don't trust", text)
        self.assertEqual(self.file("bridge-esp32c3").read_bytes(), before)
        self.trust(self.public[1:], **released)
        self.assertFalse(self.sign(1)[1])

    def test_it_signs_only_once(self):
        self.assertFalse(self.sign()[1])
        self.assertIn("signed already", self.sign()[0])

    def test_it_finds_what_changed_after_the_signature(self):
        def check_fails():
            return self.run_tool(tool.check_folder)[1]

        self.assertTrue(check_fails())
        self.assertFalse(self.sign()[1])
        for kind in ("ota", "factory"):
            file = self.file("bridge-usb-esp32", kind)
            good = file.read_bytes()
            for at in (-190, -1):
                changed = bytearray(good)
                changed[at] ^= 1
                file.write_bytes(changed)
                self.assertTrue(check_fails())
            file.write_bytes(good)
        self.assertFalse(check_fails())
        # The firmware of another kind of bridge
        for kind in ("ota", "factory"):
            other = self.file("bridge-esp32c3", kind).read_bytes()
            self.file("bridge-usb-esp32", kind).write_bytes(other)
        self.assertTrue(check_fails())

    def test_every_bridge_must_be_there(self):
        self.file("bridge-usb-esp32", "factory").unlink()
        text, failed = self.sign()
        self.assertTrue(failed)
        self.assertIn("espnow2mqtt-bridge-usb-esp32.factory.bin", text)

    def test_the_facts_are_the_ones_that_the_bridge_reads(self):
        # test/host/test_bridge_firmware.cpp has the same ones
        self.assertEqual(
            tool.facts(b"an image", "bridge-usb", "0.44.0").hex(),
            "65326d2d6669726d776172652d31" + "0a6272696467655f757362" + "06302e34342e30"
            "e0ab0000" + "08000000"
            "a5df3fde7b200c3fa2791144c7e05c5c2bced4c6ad863d3a4cf76c972c1712f9",
        )

    def test_versions_become_build_numbers(self):
        self.assertEqual(tool.build_number("0.44.0"), 44000)
        self.assertEqual(tool.build_number("1.2.3"), 1002003)
        with self.assertRaises(SystemExit):
            tool.build_number("1.1000.0")


class Keys(unittest.TestCase):
    def test_the_file_in_the_repo(self):
        keys = tool.trusted_keys()
        self.assertEqual(len(keys), len(set(keys)))
        # One key alone could get lost
        self.assertNotEqual(len(keys), 1)

    def test_what_released_bridges_trust(self):
        key = base64.b64encode(b"\x04" + bytes(64)).decode()
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)

            def git(*command):
                who = ["-c", "user.name=test", "-c", "user.email=test@example.com"]
                command = ["git", *who, "-c", "commit.gpgsign=false", *command]
                subprocess.run(command, cwd=root, check=True, capture_output=True)

            git("init")
            with self.assertRaises(SystemExit):
                tool.released_keys(root)
            for tag, text in (("v0.1.0", None), ("v0.2.0", "# none\n"), ("v0.3.0", f"{key}\n")):
                if text is not None:
                    (root / tool.KEYS).parent.mkdir(parents=True, exist_ok=True)
                    (root / tool.KEYS).write_text(text)
                    git("add", ".")
                git("commit", "--allow-empty", "-m", tag)
                git("tag", tag)
            self.assertEqual(tool.released_keys(root), {"v0.3.0": [b"\x04" + bytes(64)]})
            with mock.patch.object(tool, "UPDATES_FROM", "0.4.0"):
                self.assertEqual(tool.released_keys(root), {})

    def test_making_them(self):
        with tempfile.TemporaryDirectory() as name, contextlib.chdir(name):
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                tool.make_keys()
            lines = out.getvalue().splitlines()[-2:]
            for file, line in zip(tool.KEY_FILES, lines, strict=True):
                self.assertEqual(Path(file).stat().st_mode & 0o777, 0o600)
                self.assertEqual(tool.parse_keys(line), [tool.public_key(Path(file).read_bytes())])
                self.assertNotIn(Path(file).read_text().splitlines()[1], out.getvalue())
            with self.assertRaises(SystemExit):
                tool.make_keys()


if __name__ == "__main__":
    unittest.main()
