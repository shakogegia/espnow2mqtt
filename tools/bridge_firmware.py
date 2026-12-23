#!/usr/bin/env python3
"""Builds the bridge firmware for the browser installer, and describes the builds.

  tools/bridge_firmware.py --matrix               the builds, as JSON for GitHub Actions
  tools/bridge_firmware.py build <build> <folder> compiles one, such as esp32s3-uart
  tools/bridge_firmware.py manifests <folder>     writes the manifests for all builds in it
"""

import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

from version import ROOT, check

REPO = "https://github.com/shakogegia/espnow2mqtt"

# The names that ESP Web Tools and ESPHome have for each chip
CHIPS = {
    "esp32": "ESP32",
    "esp32s2": "ESP32-S2",
    "esp32s3": "ESP32-S3",
    "esp32c2": "ESP32-C2",
    "esp32c3": "ESP32-C3",
    "esp32c5": "ESP32-C5",
    "esp32c6": "ESP32-C6",
    "esp32c61": "ESP32-C61",
}
# Chips without USB. Their boards always have a serial chip, so one build fits all.
SERIAL_ONLY = {"esp32", "esp32c2"}

# (build, chip, ESP Web Tools' serialType)
BUILDS = [
    build
    for chip in CHIPS
    for build in (
        [(chip, chip, None)]
        if chip in SERIAL_ONLY
        else [(chip, chip, "cdc"), (f"{chip}-uart", chip, "uart")]
    )
]


def file_name(build: str, kind: str) -> str:
    return f"espnow2mqtt-bridge-{build}.{kind}.bin"


def compile_build(name: str, out: Path) -> None:
    chip, serial = next((c, s) for b, c, s in BUILDS if b == name)
    config = "bridge-installer-uart.yaml" if serial == "uart" else "bridge-installer.yaml"
    data = Path(os.environ.get("ESPHOME_DATA_DIR", ROOT / "build/esphome")).resolve()
    substitutions = {"version": check(), "chip": chip, "source": "../components"}
    subprocess.run(
        [
            os.environ.get("ESPHOME", str(ROOT / "build/esphome-venv/bin/esphome")),
            *(arg for key, value in substitutions.items() for arg in ("-s", key, value)),
            "compile",
            str(ROOT / "firmware" / config),
        ],
        env=os.environ | {"ESPHOME_DATA_DIR": str(data)},
        check=True,
    )
    out.mkdir(parents=True, exist_ok=True)
    for kind in ("factory", "ota"):
        found = list((data / "build/espnow2mqtt").rglob(f"firmware.{kind}.bin"))
        if len(found) != 1:
            sys.exit(f"Expected one firmware.{kind}.bin, but found {found}")
        shutil.copy(found[0], out / file_name(name, kind))


def write_manifests(folder: Path) -> None:
    version = check()

    def entry(name: str, chip: str, serial: str | None) -> dict:
        ota = folder / file_name(name, "ota")
        return {
            "chipFamily": CHIPS[chip],
            **({"serialType": serial} if serial else {}),
            "parts": [{"path": file_name(name, "factory"), "offset": 0}],
            "ota": {
                "path": ota.name,
                "md5": hashlib.md5(ota.read_bytes()).hexdigest(),
                "release_url": f"{REPO}/releases/tag/v{version}",
            },
        }

    def write(name: str, builds: list) -> None:
        for build, *_ in builds:
            for kind in ("factory", "ota"):
                if not (folder / file_name(build, kind)).is_file():
                    sys.exit(f"{file_name(build, kind)} is missing")
        manifest = {
            "name": "ESP-NOW Bridge",
            "version": version,
            "new_install_prompt_erase": True,
            "builds": [entry(*build) for build in builds],
        }
        (folder / name).write_text(json.dumps(manifest, indent=2) + "\n")

    # An updating bridge takes the first build for its chip, so cdc comes before uart
    # here, and the uart builds have a manifest of their own.
    write("manifest.json", BUILDS)
    write("manifest-uart.json", [b for b in BUILDS if b[2] == "uart"])


if __name__ == "__main__":
    match sys.argv[1:]:
        case ["--matrix"]:
            print(json.dumps([name for name, _, _ in BUILDS]))
        case ["build", name, out] if name in {b[0] for b in BUILDS}:
            compile_build(name, Path(out))
        case ["manifests", folder]:
            write_manifests(Path(folder))
        case _:
            sys.exit(__doc__)
