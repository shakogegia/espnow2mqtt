"""Reads and signs the firmware of a device, for updates over ESP-NOW.

tools/ota.py uses this file too, without Home Assistant. So it needs only the package
cryptography, which Home Assistant has already.
"""

import base64
import hashlib
import re
import struct
from typing import Final, NamedTuple

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.asymmetric.utils import decode_dss_signature

TOPIC: Final = "espnow2mqtt/firmware"

# These match lib/espnow2mqtt/src/espnow2mqtt/firmware.h
LABEL: Final = b"e2m-firmware-1"
BLOCK: Final = 2000
UPDATES: Final = struct.Struct("<16s36s32s92sI")
PRODUCT: Final = re.compile(r"[a-z0-9_]{1,32}")

# The first byte of an ESP image, its chip, and the word at the start of its app description
IMAGE_MAGIC: Final = 0xE9
CHIP_AT: Final = 12
APP_MAGIC_AT: Final = 32
APP_MAGIC: Final = struct.pack("<I", 0xABCD5432)

CHIPS: Final = {
    0: "ESP32",
    2: "ESP32-S2",
    5: "ESP32-C3",
    9: "ESP32-S3",
    12: "ESP32-C2",
    13: "ESP32-C6",
    20: "ESP32-C61",
    23: "ESP32-C5",
    32: "ESP32-S31",
}


class FirmwareError(Exception):
    """Something that the user can fix. The key says what, as in the translations."""

    def __init__(self, key: str, **placeholders: str) -> None:
        """Keep what the message needs."""
        super().__init__(key)
        self.key = key
        self.placeholders = placeholders


# The key


def make_key() -> bytes:
    """Return a new private key, as the text of a PEM file."""
    return ec.generate_private_key(ec.SECP256R1()).private_bytes(
        serialization.Encoding.PEM,
        serialization.PrivateFormat.PKCS8,
        serialization.NoEncryption(),
    )


def load_key(pem: bytes) -> ec.EllipticCurvePrivateKey:
    """Return the private key in a PEM file."""
    try:
        key = serialization.load_pem_private_key(pem, password=None)
    except (TypeError, ValueError) as err:
        raise FirmwareError("invalid_firmware_key") from err
    if not isinstance(key, ec.EllipticCurvePrivateKey) or not isinstance(key.curve, ec.SECP256R1):
        raise FirmwareError("invalid_firmware_key")
    return key


def public_text(key: ec.EllipticCurvePrivateKey) -> str:
    """Return the public key as a device has it in its firmware."""
    point = key.public_key().public_bytes(
        serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint
    )
    return base64.b64encode(point).decode()


# The firmware


class Updates(NamedTuple):
    """What a firmware says about itself, see e2m::Updates."""

    product: str
    version: str
    public_key: str
    build: int


def _text(field: bytes) -> str:
    return field.split(b"\0", 1)[0].decode()


def find_updates(image: bytes) -> Updates:
    """Return what the firmware says about itself, if a device could take it."""
    if len(image) < APP_MAGIC_AT + 4 or image[0] != IMAGE_MAGIC:
        raise FirmwareError("no_firmware")
    if image[APP_MAGIC_AT : APP_MAGIC_AT + 4] != APP_MAGIC:
        raise FirmwareError("factory_firmware")
    found = set()
    marker = LABEL.ljust(16, b"\0")
    at = image.find(marker)
    while at >= 0:
        if at + UPDATES.size <= len(image):
            _, product, version, public_key, build = UPDATES.unpack_from(image, at)
            try:
                updates = Updates(_text(product), _text(version), _text(public_key), build)
                key_size = len(base64.b64decode(updates.public_key, validate=True))
            except ValueError:
                key_size = 0
            # The library has the marker's text in other places too
            if key_size == 65 and PRODUCT.fullmatch(updates.product):
                found.add(updates)
        at = image.find(marker, at + 1)
    if len(found) != 1:
        raise FirmwareError("firmware_without_updates")
    return found.pop()


def chip(image: bytes) -> str | None:
    """Return the chip that the firmware is for, or None for one that is not known here."""
    return CHIPS.get(struct.unpack_from("<H", image, CHIP_AT)[0])


# What goes to the MQTT server


def _str(text: str) -> bytes:
    data = text.encode()
    return bytes([len(data)]) + data


def make_manifest(image: bytes, updates: Updates, key: ec.EllipticCurvePrivateKey) -> bytes:
    """Return the signed facts about a firmware. A device believes nothing else."""
    signed = LABEL + _str(updates.product) + _str(updates.version)
    signed += struct.pack("<II", updates.build, len(image)) + hashlib.sha256(image).digest()
    r, s = decode_dss_signature(key.sign(signed, ec.ECDSA(hashes.SHA256())))
    return signed + r.to_bytes(32, "big") + s.to_bytes(32, "big")


def read_manifest(manifest: bytes) -> tuple[int, bytes] | None:
    """Return the build and the SHA-256, or None if it is damaged."""
    try:
        at = len(LABEL)
        if manifest[:at] != LABEL:
            return None
        for _ in range(2):
            at += 1 + manifest[at]
        build, _, digest = struct.unpack_from("<II32s", manifest, at)
    except (IndexError, struct.error):
        return None
    return build, digest


def check_published(manifest: bytes, image: bytes, updates: Updates) -> None:
    """Refuse a firmware that is not newer than the one with this manifest on the server.

    The same firmware is fine, because that repairs what is missing.
    """
    if (old := read_manifest(manifest)) is None:
        return
    build, digest = old
    same = build == updates.build and digest == hashlib.sha256(image).digest()
    if build >= updates.build and not same:
        raise FirmwareError(
            "newer_build_published",
            product=updates.product,
            published=str(build),
            build=str(updates.build),
        )


def make_blocks(image: bytes, updates: Updates) -> dict[str, bytes]:
    """Return the topics and the pieces of a firmware."""
    base = f"{TOPIC}/{updates.product}/{updates.build}"
    return {f"{base}/{at // BLOCK}": image[at : at + BLOCK] for at in range(0, len(image), BLOCK)}
