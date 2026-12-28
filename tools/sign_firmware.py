#!/usr/bin/env python3
"""Signs the firmware of the bridge, so that a bridge takes updates only from this project.

  tools/sign_firmware.py keys            makes the two keys, on your own computer
  tools/sign_firmware.py sign <folder>   signs the firmware of every bridge in it, with the
                                         private key in the variable FIRMWARE_SIGNING_KEY
  tools/sign_firmware.py check <folder>  fails if one of them isn't signed

A bridge trusts the public keys in components/espnow2mqtt/update-keys.txt. As long as there
are none, "sign" and "check" do nothing. CONTRIBUTING.md says who has the private keys.

It needs only Python and OpenSSL, so that nobody else's code runs next to the key.
"""

import base64
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from firmware import BUILDS, Build
from version import ROOT, check

KEYS = "components/espnow2mqtt/update-keys.txt"
VARIABLE = "FIRMWARE_SIGNING_KEY"
# The oldest release from which a bridge has to get every new one. Raise it only if no key is left
# that the older ones trust: their bridges then need a cable
UPDATES_FROM = "0.0.0"
KEY_FILES = ("bridge-signing-key.pem", "bridge-spare-key.pem")

# These match lib/espnow2mqtt/src/espnow2mqtt/firmware.h and bridge_firmware.h
LABEL = b"e2m-firmware-1"
SIGNATURE = 64
BUILD_STEP = 1000

# What comes before the 65 bytes of a P-256 public key in the DER format
PUBLIC_KEY_HEADER = bytes.fromhex("3059301306072a8648ce3d020106082a8648ce3d030107034200")
PUBLIC_KEY = 65

IMAGE_MAGIC = 0xE9
IMAGE_HEADER = 24
SEGMENT_HEADER = 8
DIGEST = 32


# OpenSSL


def openssl(*command: str, data: bytes = b"") -> bytes:
    run = subprocess.run(["openssl", *command], input=data, capture_output=True)
    if run.returncode:
        # Its messages name files and formats, never a key
        sys.exit(f"openssl {command[0]} failed: {run.stderr.decode(errors='replace').strip()}")
    return run.stdout


def public_key(private: bytes) -> bytes:
    der = openssl("ec", "-pubout", "-outform", "DER", data=private)
    if not der.startswith(PUBLIC_KEY_HEADER) or len(der) != len(PUBLIC_KEY_HEADER) + PUBLIC_KEY:
        sys.exit("This is not a key from: tools/sign_firmware.py keys")
    return der[len(PUBLIC_KEY_HEADER) :]


def signature_of(message: bytes, private: bytes) -> bytes:
    """Return r and s, as the bridge wants them."""
    # OpenSSL takes only one of the two from its input. The message is no secret
    with tempfile.NamedTemporaryFile() as file:
        file.write(message)
        file.flush()
        der = openssl("dgst", "-sha256", "-sign", "/dev/stdin", file.name, data=private)
    numbers, at = [], 2
    for _ in range(2):
        size = der[at + 1]
        numbers.append(int.from_bytes(der[at + 2 : at + 2 + size], "big"))
        at += 2 + size
    return b"".join(number.to_bytes(SIGNATURE // 2, "big") for number in numbers)


def is_right(message: bytes, signature: bytes, key: bytes) -> bool:
    der = b""
    for half in (signature[: SIGNATURE // 2], signature[SIGNATURE // 2 :]):
        number = int.from_bytes(half, "big")
        digits = number.to_bytes(number.bit_length() // 8 + 1, "big")
        der += bytes([2, len(digits)]) + digits
    with tempfile.TemporaryDirectory() as name:
        folder = Path(name)
        (folder / "key").write_bytes(PUBLIC_KEY_HEADER + key)
        (folder / "signature").write_bytes(bytes([0x30, len(der)]) + der)
        command = ["openssl", "dgst", "-sha256", "-keyform", "DER", "-verify", folder / "key"]
        command += ["-signature", folder / "signature"]
        return subprocess.run(command, input=message, capture_output=True).returncode == 0


# The public keys


def parse_keys(text: str) -> list[bytes]:
    lines = [line for line in text.splitlines() if line and not line.startswith("#")]
    keys = [base64.b64decode(line, validate=True) for line in lines]
    if any(len(key) != PUBLIC_KEY or key[0] != 4 for key in keys):
        sys.exit(f"{KEYS} has a line that is not a public key")
    return keys


def trusted_keys() -> list[bytes]:
    return parse_keys((ROOT / KEYS).read_text())


def released_keys(root: Path = ROOT) -> dict[str, list[bytes]]:
    """Return the keys that the bridges of each release trust, since UPDATES_FROM. Some had none."""

    def git(*command: str) -> subprocess.CompletedProcess:
        return subprocess.run(["git", *command], cwd=root, capture_output=True, text=True)

    tags = git("tag", "--list", "v*").stdout.split()
    if not tags:
        sys.exit("There are no tags here, to see which keys the released bridges trust")
    oldest = build_number(UPDATES_FROM)
    tags = [tag for tag in tags if build_number(tag.removeprefix("v")) >= oldest]
    found = {tag: git("show", f"{tag}:{KEYS}") for tag in tags}
    keys = {tag: parse_keys(shown.stdout) for tag, shown in found.items() if not shown.returncode}
    return {tag: some for tag, some in keys.items() if some}


# The firmware


def image_size(image: bytes) -> int:
    """Return where the chip sees the end of the image, as esp_image_get_metadata() does."""
    if len(image) < IMAGE_HEADER or image[0] != IMAGE_MAGIC:
        return 0
    at = IMAGE_HEADER
    for _ in range(image[1]):
        if at + SEGMENT_HEADER > len(image):
            return 0
        at += SEGMENT_HEADER + struct.unpack_from("<I", image, at + 4)[0]
    at = (at + 16) & ~15  # up to the checksum, which is the last byte of a line
    return at + DIGEST * (image[IMAGE_HEADER - 1] == 1)


def build_number(version: str) -> int:
    major, minor, patch = (int(part) for part in version.split("."))
    if max(minor, patch) >= BUILD_STEP:
        sys.exit(f"{version} has a number that is too high for a build number")
    return (major * BUILD_STEP + minor) * BUILD_STEP + patch


def facts(image: bytes, product: str, version: str) -> bytes:
    """Return what the signature is for."""
    out = LABEL
    for text in (product.replace("-", "_"), version):
        out += bytes([len(text)]) + text.encode()
    out += struct.pack("<II", build_number(version), len(image))
    return out + hashlib.sha256(image).digest()


def bridges(folder: Path) -> list[tuple[Build, Path, Path]]:
    """Return each build of the bridge, with its file for updates and the one for a cable."""
    found = [
        (build, folder / build.file("ota"), folder / build.file("factory"))
        for build in BUILDS.values()
        if build.product.startswith("bridge")
    ]
    if missing := [file.name for _, *files in found for file in files if not file.is_file()]:
        sys.exit(f"{folder} doesn't have {', '.join(missing)}")
    return found


def problem_of(build: Build, ota: Path, factory: Path, keys: list[bytes]) -> str | None:
    """Return why a bridge would refuse this firmware, or None."""
    data = ota.read_bytes()
    size = image_size(data)
    image, seal = data[:size], data[size:]
    expected = facts(image, build.product, check())
    if len(seal) != 1 + len(expected) + SIGNATURE or seal[0] != len(seal) - 1:
        return f"{ota.name} has no signature behind its image"
    if seal[1:-SIGNATURE] != expected:
        return f"{ota.name} has a signature for something else"
    if not any(is_right(expected, seal[-SIGNATURE:], key) for key in keys):
        return f"{ota.name} is not signed with a key in {KEYS}"
    # A bridge that was installed with it checks only if it finds its own signature
    if not factory.read_bytes().endswith(data):
        return f"{factory.name} doesn't end with {ota.name}"
    return None


# Commands


def make_keys() -> None:
    for name in KEY_FILES:
        if Path(name).exists():
            sys.exit(f"{name} is here already. Bridges may trust it, so nothing replaces it")
    for name in KEY_FILES:
        key = openssl("ecparam", "-name", "prime256v1", "-genkey", "-noout")
        with os.fdopen(os.open(name, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as file:
            file.write(key)
    print(f"Made {' and '.join(KEY_FILES)}. Never share these files.\n")
    print(f"These two lines are public, and go to {KEYS}:")
    for name in KEY_FILES:
        print(base64.b64encode(public_key(Path(name).read_bytes())).decode())


def sign(folder: Path) -> None:
    if not (keys := trusted_keys()):
        print(f"{KEYS} has no key, so nothing gets signed")
        return
    if not (private := os.environ.get(VARIABLE, "").encode()):
        sys.exit(f"{VARIABLE} is empty, and without a signature bridges would refuse this release")
    public = public_key(private)
    if public not in keys:
        sys.exit(f"The key in {VARIABLE} is not in {KEYS}, so bridges would refuse this release")
    if public != keys[0]:
        sys.exit(f"{VARIABLE} has the spare key. The first key in {KEYS} signs releases")
    # Somebody may update from any of them, without the releases in between
    if left_behind := [tag for tag, old in released_keys().items() if public not in old]:
        sys.exit(f"Bridges with {', '.join(left_behind)} don't trust the key in {VARIABLE}")
    for build, ota, factory in bridges(folder):
        image = ota.read_bytes()
        if image_size(image) != len(image):
            sys.exit(f"{ota.name} is not one image, or it is signed already")
        if not factory.read_bytes().endswith(image):
            sys.exit(f"{factory.name} doesn't end with {ota.name}")
        message = facts(image, build.product, check())
        seal = message + signature_of(message, private)
        for file in (ota, factory):
            with file.open("ab") as out:
                out.write(bytes([len(seal)]) + seal)
        print(f"Signed {ota.name} and {factory.name}")
    check_folder(folder)


def check_folder(folder: Path) -> None:
    if not (keys := trusted_keys()):
        print(f"{KEYS} has no key, so there is nothing to check")
        return
    problems = [problem for files in bridges(folder) if (problem := problem_of(*files, keys))]
    if problems:
        sys.exit("\n".join(problems))
    print("Every firmware of the bridge has a right signature")


if __name__ == "__main__":
    match sys.argv[1:]:
        case ["keys"]:
            make_keys()
        case ["sign", folder]:
            sign(Path(folder))
        case ["check", folder]:
            check_folder(Path(folder))
        case _:
            sys.exit(__doc__)
