#!/usr/bin/env python3
"""Builds the firmware for the browser installer, and describes the builds.

  tools/firmware.py --matrix               the builds, as JSON for GitHub Actions
  tools/firmware.py build <build> <folder> compiles one, such as bridge-esp32s3-uart
  tools/firmware.py manifests <folder>     writes the manifests for all builds in it
"""

from dataclasses import dataclass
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
    "esp8266": "ESP8266",
}
# Chips without USB. Their boards always have a serial chip, so one build fits all.
SERIAL_ONLY = {"esp32", "esp32c2"}
# Can be a device, but not the bridge
DEVICE_ONLY = {"esp8266"}


@dataclass(frozen=True)
class Build:
    product: str  # bridge or test-device
    chip: str
    config: str  # in the repo
    esphome_name: str
    serial: str | None = None  # ESP Web Tools' serialType

    @property
    def name(self) -> str:
        return f"{self.product}-{self.chip}" + ("-uart" if self.serial == "uart" else "")

    def file(self, kind: str) -> str:
        return f"espnow2mqtt-{self.name}.{kind}.bin"


def bridge(chip: str) -> list[Build]:
    usb = "firmware/bridge-installer.yaml"
    if chip in SERIAL_ONLY:
        return [Build("bridge", chip, usb, "espnow2mqtt")]
    return [
        Build("bridge", chip, usb, "espnow2mqtt", "cdc"),
        Build("bridge", chip, "firmware/bridge-installer-uart.yaml", "espnow2mqtt", "uart"),
    ]


BRIDGE = [build for chip in CHIPS if chip not in DEVICE_ONLY for build in bridge(chip)]
# The page doesn't talk to this one after the installation, so one build per chip is enough.
TEST_DEVICE = [
    Build(
        "test-device",
        chip,
        "firmware/test-device-esp8266.yaml" if chip == "esp8266" else "examples/esphome/test-device.yaml",
        "espnow-test-device",
    )
    for chip in CHIPS
]
BUILDS = {build.name: build for build in BRIDGE + TEST_DEVICE}


def compile_build(build: Build, out: Path) -> None:
    config = ROOT / build.config
    data = Path(os.environ.get("ESPHOME_DATA_DIR", ROOT / "build/esphome")).resolve()
    substitutions = {
        "version": check(),
        "chip": build.chip,
        # From the folder of the config
        "source": os.path.relpath(ROOT / "components", config.parent),
    }
    subprocess.run(
        [
            os.environ.get("ESPHOME", str(ROOT / "build/esphome-venv/bin/esphome")),
            *(arg for key, value in substitutions.items() for arg in ("-s", key, value)),
            "compile",
            str(config),
        ],
        env=os.environ | {"ESPHOME_DATA_DIR": str(data)},
        check=True,
    )
    out.mkdir(parents=True, exist_ok=True)
    for kind in ("factory", "ota"):
        found = list((data / "build" / build.esphome_name).rglob(f"firmware.{kind}.bin"))
        if len(found) != 1:
            sys.exit(f"Expected one firmware.{kind}.bin, but found {found}")
        shutil.copy(found[0], out / build.file(kind))


def write_manifest(folder: Path, name: str, title: str, builds: list[Build], **extra) -> None:
    version = check()

    def entry(build: Build) -> dict:
        for kind in ("factory", "ota"):
            if not (folder / build.file(kind)).is_file():
                sys.exit(f"{build.file(kind)} is missing")
        return {
            "chipFamily": CHIPS[build.chip],
            **({"serialType": build.serial} if build.serial else {}),
            "parts": [{"path": build.file("factory"), "offset": 0}],
            "ota": {
                "path": build.file("ota"),
                "md5": hashlib.md5((folder / build.file("ota")).read_bytes()).hexdigest(),
                "release_url": f"{REPO}/releases/tag/v{version}",
            },
        }

    manifest = {"name": title, "version": version, **extra, "builds": [entry(b) for b in builds]}
    (folder / name).write_text(json.dumps(manifest, indent=2) + "\n")


def write_manifests(folder: Path) -> None:
    # An updating bridge takes the first build for its chip, so cdc comes before uart
    # here, and the uart builds have a manifest of their own.
    write_manifest(folder, "manifest.json", "ESP-NOW Bridge", BRIDGE, new_install_prompt_erase=True)
    write_manifest(folder, "manifest-uart.json", "ESP-NOW Bridge",
                   [b for b in BRIDGE if b.serial == "uart"])
    # It has no Wi-Fi to ask for.
    write_manifest(folder, "manifest-test-device.json", "ESP-NOW test device", TEST_DEVICE,
                   new_install_prompt_erase=True, new_install_improv_wait_time=0)


if __name__ == "__main__":
    match sys.argv[1:]:
        case ["--matrix"]:
            print(json.dumps(list(BUILDS)))
        case ["build", name, out] if name in BUILDS:
            compile_build(BUILDS[name], Path(out))
        case ["manifests", folder]:
            write_manifests(Path(folder))
        case _:
            sys.exit(__doc__)
