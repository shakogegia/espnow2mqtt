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
import getpass
import importlib.util
import os
from pathlib import Path
import queue
import sys
import time

ROOT = Path(__file__).resolve().parents[1]

# Home Assistant signs with the same code. Not as a package, because that needs Home Assistant
_spec = importlib.util.spec_from_file_location(
    "firmware_format", ROOT / "custom_components/espnow2mqtt/firmware.py"
)
firmware = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(firmware)

KEY_FILE = "firmware-key.pem"
TIMEOUT_S = 20

TEXTS = {
    "invalid_firmware_key": "This is not a key from tools/ota.py key",
    "no_firmware": "This is not a firmware for an ESP32 or an ESP8266",
    "factory_firmware": "This file is not only the app. Take firmware.bin (or firmware.ota.bin), "
    "not the factory or merged file",
    "damaged_firmware": "This firmware is damaged. Build it again",
    "firmware_without_updates": "This firmware can't get updates. It needs 'updates:' in ESPHome, "
    "or DeviceOptions::updates in Arduino, with your public key",
    "newer_build_published": "Build {published} of {product} is already published, and this is "
    "build {build}. Raise the build number, or devices would ignore it",
}


class Problem(Exception):
    """Something that the user can fix."""


# The key


def make_key(path: Path) -> None:
    # Never replaces a key, because the devices trust only the one they know
    with os.fdopen(os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as file:
        file.write(firmware.make_key())


def load_key(path: Path):
    try:
        return firmware.load_key(path.read_bytes())
    except FileNotFoundError:
        raise Problem(f"There is no key at {path}. Make one with: tools/ota.py key") from None


# The MQTT server


class Server:
    def __init__(self, args: argparse.Namespace) -> None:
        import paho.mqtt.client as mqtt  # noqa: PLC0415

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
        base = f"{firmware.TOPIC}/{product}"
        end = f"{base}/end"
        # With QoS 1, Mosquitto drops what comes after 1000 waiting messages
        self._client.subscribe(f"{base}/#", qos=0)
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


def publish(server: Server, image: bytes, updates: firmware.Updates, manifest: bytes) -> None:
    base = f"{firmware.TOPIC}/{updates.product}"
    before = server.retained(updates.product)
    firmware.check_published(before.get(base, b""), image, updates)
    blocks = firmware.make_blocks(image, updates)
    not_kept = Problem(
        "The MQTT server didn't keep everything. Check that it allows retained messages of "
        f"{firmware.BLOCK} bytes, and at least {len(blocks) + 1} of them"
    )
    # A device sees a new manifest only when all of its blocks are there
    server.keep(blocks)
    kept = server.retained(updates.product)
    if any(kept.get(topic) != block for topic, block in blocks.items()):
        useless = firmware.useless_topics(before, base, manifest, blocks)
        server.keep(dict.fromkeys(useless, b""))
        raise not_kept
    server.keep({base: manifest})
    server.keep({topic: b"" for topic in before if topic != base and topic not in blocks})

    after = server.retained(updates.product)
    if after != {base: manifest, **blocks}:
        raise not_kept


# Commands


def key_command(args: argparse.Namespace) -> None:
    if args.key.exists():
        key = load_key(args.key)
    else:
        make_key(args.key)
        key = load_key(args.key)
        print(f"Made {args.key}. Keep a copy in a safe place, and never share it.")
    print(f"The public key for your devices is:\n{firmware.public_text(key)}")


def publish_command(args: argparse.Namespace) -> None:
    key = load_key(args.key)
    try:
        image = args.firmware.read_bytes()
    except OSError as err:
        raise Problem(f"Can't read {args.firmware}: {err.strerror}") from err
    updates = firmware.find_updates(image)
    if updates.public_key != firmware.public_text(key):
        raise Problem(
            f"This firmware trusts another key than the one in {args.key}. "
            "Devices would take it, but never again an update from you"
        )
    server = Server(args)
    try:
        publish(server, image, updates, firmware.make_manifest(image, updates, key))
    finally:
        server.close()
    name = f"{updates.version} (build {updates.build})" if updates.version else f"build {updates.build}"
    print(f"Published {updates.product} {name}, {len(image)} bytes.")
    print("Home Assistant now offers it on the page of each device that runs an older build.")


def remove_command(args: argparse.Namespace) -> None:
    if not firmware.PRODUCT.fullmatch(args.product):
        raise Problem("A product has only a-z, 0-9 and _")
    server = Server(args)
    try:
        found = server.retained(args.product)
        base = f"{firmware.TOPIC}/{args.product}"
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
    except firmware.FirmwareError as error:
        sys.exit(TEXTS[error.key].format(**error.placeholders))
    except Problem as problem:
        sys.exit(str(problem))


if __name__ == "__main__":
    main()
