"""What tools/ota.py makes, and what it refuses."""

import base64
from pathlib import Path
import re
import struct
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

from cryptography.exceptions import InvalidSignature  # noqa: E402
from cryptography.hazmat.primitives import hashes, serialization  # noqa: E402
from cryptography.hazmat.primitives.asymmetric import ec  # noqa: E402
from cryptography.hazmat.primitives.asymmetric.utils import encode_dss_signature  # noqa: E402
from firmware import SENSOR  # noqa: E402
import ota  # noqa: E402
import sign_release  # noqa: E402
from ota import firmware  # noqa: E402

KEY = ec.derive_private_key(12345, ec.SECP256R1())


def make_image(build: int = 5, product: str = "garden", size: int = 4321, key=KEY) -> bytes:
    updates = firmware.UPDATES.pack(
        firmware.LABEL, product.encode(), b"1.2.0", firmware.public_text(key).encode(), build
    )
    head = bytes([0xE9]) + bytes(11) + b"\x05" + bytes(19) + firmware.APP_MAGIC
    # The library itself has the label too
    body = b"e2m-firmware-1\0\0can't" + bytes(300) + updates
    return (head + body).ljust(size, b"\x5a")


def crc_of_the_core(image: bytes) -> int:
    """As crc8266() in the core's elf2bin.py, bit by bit."""
    crc = 0xFFFFFFFF
    for byte in image:
        for bit in range(7, -1, -1):
            high = crc >> 31 != byte >> bit & 1
            crc = (crc << 1 & 0xFFFFFFFF) ^ (0x04C11DB7 if high else 0)
    return crc


def make_esp8266_image(**more) -> bytes:
    app = make_image(**more).replace(firmware.APP_MAGIC, bytes(4))
    image = bytearray(bytes([0xE9]).ljust(4096, b"\xaa") + app)
    struct.pack_into("<II", image, 4112, 0, 0)
    struct.pack_into("<II", image, 4112, len(image), crc_of_the_core(image))
    return bytes(image)


class FakeServer:
    def __init__(self):
        self.topics: dict[str, bytes] = {}
        self.log: list[str] = []
        self.forgets = False

    def retained(self, product):
        base = f"{firmware.TOPIC}/{product}"
        return {t: p for t, p in self.topics.items() if t == base or t.startswith(base + "/")}

    def keep(self, messages):
        for topic, payload in messages.items():
            self.log.append(topic)
            self.topics.pop(topic, None)
            if payload and not (self.forgets and topic.endswith("/1")):
                self.topics[topic] = payload


def publish(server, image):
    updates = firmware.find_updates(image)
    ota.publish(server, image, updates, firmware.make_manifest(image, updates, KEY))


class Key(unittest.TestCase):
    def test_comes_back_and_is_never_replaced(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "key.pem"
            ota.make_key(path)
            self.assertEqual(path.stat().st_mode & 0o777, 0o600)
            self.assertEqual(len(firmware.public_text(ota.load_key(path))), 88)
            with self.assertRaises(FileExistsError):
                ota.make_key(path)

    def test_is_missing_or_wrong(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "key.pem"
            with self.assertRaisesRegex(ota.Problem, "ota.py key"):
                ota.load_key(path)
            path.write_text("hello")
            with self.assertRaisesRegex(firmware.FirmwareError, "invalid_firmware_key"):
                ota.load_key(path)


class Firmware(unittest.TestCase):
    def test_says_what_it_is(self):
        self.assertEqual(
            firmware.find_updates(make_image()),
            firmware.Updates("garden", "1.2.0", firmware.public_text(KEY), 5),
        )
        self.assertEqual(firmware.chip(make_image()), "ESP32-C3")

    def test_for_an_esp8266(self):
        image = make_esp8266_image()
        self.assertEqual(firmware.find_updates(image).product, "garden")
        self.assertEqual(firmware.chip(image), "ESP8266")
        with self.assertRaisesRegex(firmware.FirmwareError, "damaged_firmware"):
            firmware.find_updates(image[:-1] + b"x")
        with self.assertRaisesRegex(firmware.FirmwareError, "factory_firmware"):
            firmware.find_updates(image[:-1])

    def test_that_no_device_could_use_is_refused(self):
        app = make_image()
        for image, message in (
            (b"", "no_firmware"),
            (b"\x7fELF" + app, "no_firmware"),
            (bytes([0xE9]) + bytes(4000) + app, "factory_firmware"),
            (app.replace(b"garden", b"Garden"), "firmware_without_updates"),
            (app[:400], "firmware_without_updates"),
        ):
            with self.subTest(message), self.assertRaisesRegex(firmware.FirmwareError, message):
                firmware.find_updates(image)

    def test_manifest_is_signed(self):
        image = make_image()
        manifest = firmware.make_manifest(image, firmware.find_updates(image), KEY)
        self.assertTrue(manifest.startswith(b"e2m-firmware-1\x06garden\x051.2.0"))
        self.assertEqual(struct.unpack_from("<II", manifest, 27), (5, len(image)))
        signed, signature = manifest[:-64], manifest[-64:]
        der = encode_dss_signature(
            int.from_bytes(signature[:32], "big"), int.from_bytes(signature[32:], "big")
        )
        KEY.public_key().verify(der, signed, ec.ECDSA(hashes.SHA256()))
        with self.assertRaises(InvalidSignature):
            KEY.public_key().verify(der, signed + b"x", ec.ECDSA(hashes.SHA256()))
        self.assertIsNone(firmware.read_manifest(manifest[:30]))
        self.assertIsNone(firmware.read_manifest(b""))
        self.assertEqual(firmware.read_manifest(manifest)[0], 5)


class Messages(unittest.TestCase):
    def test_every_error_has_a_text(self):
        source = Path(firmware.__file__).read_text()
        self.assertEqual(set(re.findall(r'FirmwareError\(\s*"(\w+)"', source)), set(ota.TEXTS))


class Publish(unittest.TestCase):
    def test_a_new_build_replaces_the_old_one(self):
        server = FakeServer()
        server.topics[f"{firmware.TOPIC}/garden_two"] = b"another product"
        publish(server, make_image(5))
        server.log.clear()
        image = make_image(6)
        publish(server, image)
        base = f"{firmware.TOPIC}/garden"
        blocks = [f"{base}/6/{i}" for i in range(3)]
        # Blocks before the manifest, and the old blocks go last
        self.assertEqual(server.log, [*blocks, base, *(f"{base}/5/{i}" for i in range(3))])
        self.assertEqual(b"".join(server.topics[t] for t in blocks), image)
        self.assertEqual(len(server.topics), 5)

    def test_an_old_build_is_refused(self):
        server = FakeServer()
        publish(server, make_image(5))
        before = dict(server.topics)
        for image in (make_image(4), make_image(5, size=5000)):
            with self.assertRaisesRegex(firmware.FirmwareError, "newer_build_published"):
                publish(server, image)
        self.assertEqual(server.topics, before)

    def test_the_same_firmware_repairs_what_is_missing(self):
        server = FakeServer()
        publish(server, make_image(5))
        del server.topics[f"{firmware.TOPIC}/garden/5/1"]
        publish(server, make_image(5))
        self.assertEqual(len(server.topics), 4)

    def test_a_server_that_forgets_is_noticed(self):
        server = FakeServer()
        publish(server, make_image(5))
        before = dict(server.topics)
        server.forgets = True
        with self.assertRaisesRegex(ota.Problem, "didn't keep everything"):
            publish(server, make_image(6))
        # Devices still get the older one, whole
        self.assertEqual(server.topics, before)

    def test_a_firmware_with_a_gap_is_not_offered(self):
        server = FakeServer()
        publish(server, make_image(5))
        server.forgets = True
        with self.assertRaisesRegex(ota.Problem, "didn't keep everything"):
            publish(server, make_image(5))
        self.assertEqual(server.topics, {})


class Release(unittest.TestCase):
    """The ready sensor of a release."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        for build in SENSOR:
            if build.chip != "esp8266":
                product = f"espnow2mqtt_sensor_{build.chip}"
                (self.folder / build.file("ota")).write_bytes(make_image(15000, product))

    def pem(self, key) -> bytes:
        return key.private_bytes(
            serialization.Encoding.PEM,
            serialization.PrivateFormat.PKCS8,
            serialization.NoEncryption(),
        )

    def test_every_chip_gets_its_own_signature(self):
        signed = sign_release.sign(self.folder, self.pem(KEY))
        self.assertEqual(len(signed), 8)
        for chip, text in signed.items():
            manifest = base64.b64decode(text)
            self.assertIn(f"espnow2mqtt_sensor_{chip}".encode(), manifest)
            self.assertEqual(firmware.read_manifest(manifest)[0], 15000)

    def test_another_key_stops_the_release(self):
        with self.assertRaisesRegex(SystemExit, "trusts another key"):
            sign_release.sign(self.folder, firmware.make_key())
        with self.assertRaises(firmware.FirmwareError):
            sign_release.sign(self.folder, b"")


if __name__ == "__main__":
    unittest.main()
