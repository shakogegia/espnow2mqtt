#!/usr/bin/env python3
"""Signs the ready sensor's firmware of a release, so that a sensor takes it over ESP-NOW.

  tools/sign_release.py <folder>   writes manifest-sensor-signed.json into it

The private key comes from the variable FIRMWARE_KEY, as the text of a PEM file. The public one
is in firmware/sensor-esp32.yaml. Every sensor trusts only that one, so the key must never change:
with another one, each of them would need a cable once more.
"""

import base64
import json
import os
from pathlib import Path
import sys

from firmware import SENSOR, SIGNED
from ota import firmware


def sign(folder: Path, pem: bytes) -> dict[str, str]:
    """Return the signed facts about the firmware for each chip."""
    key = firmware.load_key(pem)
    signed = {}
    for build in SENSOR:
        if build.chip == "esp8266":  # takes firmware only over USB
            continue
        image = (folder / build.file("ota")).read_bytes()
        updates = firmware.find_updates(image)
        if updates.public_key != firmware.public_text(key):
            sys.exit(f"{build.file('ota')} trusts another key than the one in FIRMWARE_KEY")
        signed[build.chip] = base64.b64encode(firmware.make_manifest(image, updates, key)).decode()
    return signed


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    folder = Path(sys.argv[1])
    try:
        signed = sign(folder, os.environ.get("FIRMWARE_KEY", "").encode())
    except firmware.FirmwareError as err:
        sys.exit(f"Can't sign the firmware: {err}")
    (folder / SIGNED).write_text(json.dumps(signed, indent=2) + "\n")
