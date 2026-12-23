#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = ["cryptography>=43", "paho-mqtt>=2"]
# ///
"""Signs firmware for your devices and puts it on your MQTT server.

  tools/ota.py key                 make your signing key, once
  tools/ota.py publish FIRMWARE    sign a firmware and offer it to its devices
  tools/ota.py remove PRODUCT      take the firmware of a product back

`uv run tools/ota.py` gets what it needs by itself. Without uv, install the
packages first: pip install cryptography "paho-mqtt>=2"

The MQTT password comes from the variable MQTT_PASSWORD, or the tool asks for it.
Whoever has the key can put any firmware on your devices, and without it nobody
can update them, so keep a copy in a safe place.
"""

import argparse
import base64
import getpass
import hashlib
import os
from pathlib import Path
import queue
import re
import struct
import sys
import time
from typing import NamedTuple

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.asymmetric.utils import decode_dss_signature

KEY_FILE = "firmware-key.pem"
TOPIC = "espnow2mqtt/firmware"
TIMEOUT_S = 20

# These match lib/espnow2mqtt/src/espnow2mqtt/firmware.h
LABEL = b"e2m-firmware-1"
BLOCK = 2000
UPDATES = struct.Struct("<16s36s32s92sI")
PRODUCT = re.compile(r"[a-z0-9_]{1,32}")

# The first byte of an ESP image, and the word at the start of its app description
IMAGE_MAGIC = 0xE9
APP_MAGIC_AT = 32
APP_MAGIC = struct.pack("<I", 0xABCD5432)


class Problem(Exception):
    """Something that the user can fix."""


# The key


def make_key(path: Path) -> ec.EllipticCurvePrivateKey:
    key = ec.generate_private_key(ec.SECP256R1())
    pem = key.private_bytes(
        serialization.Encoding.PEM,
        serialization.PrivateFormat.PKCS8,
        serialization.NoEncryption(),
    )
    # Never replaces a key, because the devices trust only the one they know
    with os.fdopen(os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as file:
        file.write(pem)
    return key


def load_key(path: Path) -> ec.EllipticCurvePrivateKey:
    try:
        key = serialization.load_pem_private_key(path.read_bytes(), password=None)
    except FileNotFoundError:
        raise Problem(f"There is no key at {path}. Make one with: tools/ota.py key") from None
    except (TypeError, ValueError) as err:
        raise Problem(f"{path} is not a key from tools/ota.py key: {err}") from err
    if not isinstance(key, ec.EllipticCurvePrivateKey) or not isinstance(key.curve, ec.SECP256R1):
        raise Problem(f"{path} is a key of another kind")
    return key


def public_text(key: ec.EllipticCurvePrivateKey) -> str:
    point = key.public_key().public_bytes(
        serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint
    )
    return base64.b64encode(point).decode()


# The firmware


class Updates(NamedTuple):
    product: str
    version: str
    public_key: str
    build: int


def _text(field: bytes) -> str:
    return field.split(b"\0", 1)[0].decode()


def find_updates(image: bytes) -> Updates:
    """What the firmware says about itself, see e2m::Updates."""
    if len(image) < APP_MAGIC_AT + 4 or image[0] != IMAGE_MAGIC:
        raise Problem("This is not a firmware for an ESP32")
    if image[APP_MAGIC_AT : APP_MAGIC_AT + 4] != APP_MAGIC:
        raise Problem(
            "This file is not only the app. Take firmware.bin (or firmware.ota.bin), "
            "not the factory or merged file"
        )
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
        raise Problem(
            "This firmware can't get updates. It needs 'updates:' in ESPHome, or "
            "DeviceOptions::updates in Arduino, with your public key"
        )
    return found.pop()


def _str(text: str) -> bytes:
    data = text.encode()
    return bytes([len(data)]) + data


def make_manifest(image: bytes, updates: Updates, key: ec.EllipticCurvePrivateKey) -> bytes:
    signed = LABEL + _str(updates.product) + _str(updates.version)
    signed += struct.pack("<II", updates.build, len(image)) + hashlib.sha256(image).digest()
    r, s = decode_dss_signature(key.sign(signed, ec.ECDSA(hashes.SHA256())))
    return signed + r.to_bytes(32, "big") + s.to_bytes(32, "big")


def read_manifest(manifest: bytes) -> tuple[int, bytes] | None:
    """The build and the SHA-256, or None if it is damaged."""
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


# The MQTT server


class Server:
    def __init__(self, args: argparse.Namespace) -> None:
        import paho.mqtt.client as mqtt

        self._messages: queue.Queue = queue.Queue()
        self._connected: queue.Queue = queue.Queue()
        self._client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
        if args.user:
            password = os.environ.get("MQTT_PASSWORD")
            if password is None:
                password = getpass.getpass(f"MQTT password of {args.user}: ")
            self._client.username_pw_set(args.user, password)
        if args.tls:
            self._client.tls_set()
        self._client.on_connect = lambda *a: self._connected.put(a[3])
        self._client.on_message = lambda _c, _u, message: self._messages.put(message)
        port = args.port or (8883 if args.tls else 1883)
        try:
            self._client.connect(args.host, port)
        except OSError as err:
            raise Problem(f"Can't reach the MQTT server at {args.host}:{port}: {err}") from err
        self._client.loop_start()
        try:
            reason = self._connected.get(timeout=TIMEOUT_S)
        except queue.Empty:
            raise Problem(f"The MQTT server at {args.host}:{port} doesn't answer") from None
        if reason.is_failure:
            raise Problem(f"The MQTT server refused the login: {reason}")

    def close(self) -> None:
        self._client.disconnect()
        self._client.loop_stop()

    def retained(self, product: str) -> dict[str, bytes]:
        """All that the server keeps for a product."""
        base = f"{TOPIC}/{product}"
        end = f"{base}/end"
        self._client.subscribe(f"{base}/#", qos=1)
        # The server sends this one back after everything that it keeps
        self._client.publish(end, os.urandom(8), qos=1)
        found: dict[str, bytes] = {}
        while True:
            try:
                message = self._messages.get(timeout=TIMEOUT_S)
            except queue.Empty:
                raise Problem(
                    f"The MQTT server doesn't let this user read {base}/#"
                ) from None
            if message.topic == end:
                break
            if message.retain:
                found[message.topic] = message.payload
        self._client.unsubscribe(f"{base}/#")
        return found

    def keep(self, messages: dict[str, bytes]) -> None:
        """Returns once the server has them. An empty one deletes the topic."""
        sent = [
            self._client.publish(topic, payload, qos=1, retain=True)
            for topic, payload in messages.items()
        ]
        deadline = time.monotonic() + TIMEOUT_S + len(sent) / 10
        for info in sent:
            info.wait_for_publish(max(0.1, deadline - time.monotonic()))
            if not info.is_published():
                raise Problem("The MQTT server didn't take everything. Run this again")


def publish(server: Server, image: bytes, updates: Updates, manifest: bytes) -> None:
    base = f"{TOPIC}/{updates.product}"
    before = server.retained(updates.product)
    if old := read_manifest(before.get(base, b"")):
        build, digest = old
        same = build == updates.build and digest == hashlib.sha256(image).digest()
        if build >= updates.build and not same:
            raise Problem(
                f"Build {build} of {updates.product} is already published, and this is build "
                f"{updates.build}. Raise the build number, or devices would ignore it"
            )
    blocks = {
        f"{base}/{updates.build}/{at // BLOCK}": image[at : at + BLOCK]
        for at in range(0, len(image), BLOCK)
    }
    # A device sees a new manifest only when all of its blocks are there
    server.keep(blocks)
    server.keep({base: manifest})
    server.keep({topic: b"" for topic in before if topic != base and topic not in blocks})

    after = server.retained(updates.product)
    if after != {base: manifest, **blocks}:
        raise Problem(
            "The MQTT server didn't keep everything. Check that it allows retained messages of "
            f"{BLOCK} bytes, and at least {len(blocks) + 1} of them"
        )


# Commands


def key_command(args: argparse.Namespace) -> None:
    if args.key.exists():
        key = load_key(args.key)
    else:
        key = make_key(args.key)
        print(f"Made {args.key}. Keep a copy in a safe place, and never share it.")
    print(f"The public key for your devices is:\n{public_text(key)}")


def publish_command(args: argparse.Namespace) -> None:
    key = load_key(args.key)
    try:
        image = args.firmware.read_bytes()
    except OSError as err:
        raise Problem(f"Can't read {args.firmware}: {err.strerror}") from err
    updates = find_updates(image)
    if updates.public_key != public_text(key):
        raise Problem(
            f"This firmware trusts another key than the one in {args.key}. "
            "Devices would take it, but never again an update from you"
        )
    server = Server(args)
    try:
        publish(server, image, updates, make_manifest(image, updates, key))
    finally:
        server.close()
    name = f"{updates.version} (build {updates.build})" if updates.version else f"build {updates.build}"
    print(f"Published {updates.product} {name}, {len(image)} bytes.")
    print("Home Assistant now offers it on the page of each device that runs an older build.")


def remove_command(args: argparse.Namespace) -> None:
    if not PRODUCT.fullmatch(args.product):
        raise Problem("A product has only a-z, 0-9 and _")
    server = Server(args)
    try:
        found = server.retained(args.product)
        base = f"{TOPIC}/{args.product}"
        server.keep({topic: b"" for topic in found if topic == base})
        server.keep({topic: b"" for topic in found if topic != base})
    finally:
        server.close()
    print(f"Removed {args.product}." if found else f"There is no firmware for {args.product}.")


def main() -> None:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    commands = parser.add_subparsers(required=True, metavar="COMMAND")

    key_file = argparse.ArgumentParser(add_help=False)
    key_file.add_argument(
        "--key", type=Path, default=Path(KEY_FILE), help=f"your signing key ({KEY_FILE})"
    )
    server = argparse.ArgumentParser(add_help=False)
    server.add_argument("--host", required=True, help="address of the MQTT server")
    server.add_argument("--port", type=int, help="1883, or 8883 with --tls")
    server.add_argument("--user", help="MQTT user")
    server.add_argument("--tls", action="store_true", help="encrypt the connection")

    command = commands.add_parser("key", parents=[key_file], help="make or show your key")
    command.set_defaults(run=key_command)
    command = commands.add_parser(
        "publish", parents=[key_file, server], help="sign a firmware and put it on the server"
    )
    command.add_argument("firmware", type=Path, help="the firmware.bin of your build")
    command.set_defaults(run=publish_command)
    command = commands.add_parser(
        "remove", parents=[server], help="take a firmware from the server"
    )
    command.add_argument("product")
    command.set_defaults(run=remove_command)

    args = parser.parse_args()
    try:
        args.run(args)
    except Problem as problem:
        sys.exit(str(problem))


if __name__ == "__main__":
    main()
