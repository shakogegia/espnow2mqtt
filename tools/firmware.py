#!/usr/bin/env python3
"""Builds the firmware for the browser installer, and describes the builds.

tools/firmware.py --matrix               the builds, as JSON for GitHub Actions
tools/firmware.py build <build> <folder> compiles one, such as bridge-esp32s3-uart
tools/firmware.py manifests <folder>     writes the manifests for all builds in it
tools/firmware.py site <out> <release>...
                                         puts the files of releases where the website has
                                         them. The first folder is the newest release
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
# With a network socket, whose pins are in firmware/bridge-ethernet-<board>.yaml
ETHERNET_BOARDS = {
    "wt32-eth01": "esp32",
    "olimex-esp32-poe": "esp32",
    "lilygo-t-eth-lite": "esp32",
    "waveshare-esp32-s3-eth": "esp32s3",
}


@dataclass(frozen=True)
class Build:
    product: str  # bridge, bridge-usb, bridge-ethernet, test-device or sensor
    chip: str
    config: str  # in the repo
    esphome_name: str
    serial: str | None = None  # ESP Web Tools' serialType
    board: str | None = None  # if it is only for that one

    @property
    def name(self) -> str:
        if self.board:
            return f"{self.product}-{self.board}"
        return f"{self.product}-{self.chip}" + ("-uart" if self.serial == "uart" else "")

    def file(self, kind: str) -> str:
        return f"espnow2mqtt-{self.name}.{kind}.bin"


def bridge(product: str, config: str, esphome_name: str) -> list[Build]:
    builds = []
    for chip in CHIPS:
        if chip in SERIAL_ONLY:
            builds.append(Build(product, chip, f"firmware/{config}.yaml", esphome_name))
        elif chip not in DEVICE_ONLY:
            builds.append(Build(product, chip, f"firmware/{config}.yaml", esphome_name, "cdc"))
            builds.append(
                Build(product, chip, f"firmware/{config}-uart.yaml", esphome_name, "uart")
            )
    return builds


BRIDGE = bridge("bridge", "bridge-installer", "espnow2mqtt")
# Without Wi-Fi. It talks to Home Assistant over the cable.
USB_BRIDGE = bridge("bridge-usb", "bridge-usb", "espnow2mqtt-usb")
# On a network cable. The browser can't find out which board it has, so the page asks.
ETHERNET_BRIDGE = [
    Build(
        "bridge-ethernet",
        chip,
        f"firmware/bridge-ethernet-{board}.yaml",
        "espnow2mqtt",
        board=board,
    )
    for board, chip in ETHERNET_BOARDS.items()
]


def device(product: str, esphome_name: str) -> list[Build]:
    # The page doesn't talk to a device after the installation, so one build per chip is enough.
    return [
        Build(
            product,
            chip,
            f"firmware/{product}-{'esp8266' if chip == 'esp8266' else 'esp32'}.yaml",
            esphome_name,
        )
        for chip in CHIPS
    ]


TEST_DEVICE = device("test-device", "espnow-test-device")
SENSOR = device("sensor", "espnow-sensor")
BUILDS = {
    build.name: build for build in BRIDGE + USB_BRIDGE + ETHERNET_BRIDGE + TEST_DEVICE + SENSOR
}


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
    write_manifest(
        folder, "manifest-uart.json", "ESP-NOW Bridge", [b for b in BRIDGE if b.serial == "uart"]
    )
    # These have no Wi-Fi to ask for. Both kinds of USB ports need the right build here, also for
    # an update, so firmware/bridge-usb-uart.yaml has the address of the second one.
    write_manifest(
        folder,
        "manifest-usb.json",
        "ESP-NOW USB bridge",
        USB_BRIDGE,
        new_install_prompt_erase=True,
        new_install_improv_wait_time=0,
    )
    write_manifest(
        folder,
        "manifest-usb-uart.json",
        "ESP-NOW USB bridge",
        [b for b in USB_BRIDGE if b.serial == "uart"],
    )
    for build in ETHERNET_BRIDGE:
        write_manifest(
            folder,
            f"manifest-ethernet-{build.board}.json",
            "ESP-NOW Bridge",
            [build],
            new_install_prompt_erase=True,
            new_install_improv_wait_time=0,
        )
    write_manifest(
        folder,
        "manifest-test-device.json",
        "ESP-NOW test device",
        TEST_DEVICE,
        new_install_prompt_erase=True,
        new_install_improv_wait_time=0,
    )
    write_manifest(
        folder,
        "manifest-sensor.json",
        "ESP-NOW sensor",
        SENSOR,
        new_install_prompt_erase=True,
        new_install_improv_wait_time=0,
    )


def write_site(out: Path, releases: list[Path]) -> None:
    newest = releases[0]
    products = {
        "bridge": {
            name: name
            for name in (
                "manifest.json",
                "manifest-uart.json",
                "manifest-usb.json",
                "manifest-usb-uart.json",
                *(f"manifest-ethernet-{board}.json" for board in ETHERNET_BOARDS),
            )
        },
        "test-device": {"manifest-test-device.json": "manifest.json"},
        "sensor": {"manifest-sensor.json": "manifest.json"},
    }
    for product, manifests in products.items():
        for source, name in manifests.items():
            if not (newest / source).is_file():
                continue  # a release from before this product
            folder = out / product
            folder.mkdir(parents=True, exist_ok=True)
            manifest = json.loads((newest / source).read_text())
            for build in manifest["builds"]:
                for part in build["parts"]:
                    shutil.copy(newest / part["path"], folder)
                # Only a bridge updates itself. It keeps the address and the checksum for hours, so
                # they have to stay true after the next release.
                if product == "bridge":
                    build["ota"]["path"] = f"{newest.name}/{build['ota']['path']}"
            (folder / name).write_text(json.dumps(manifest, indent=2) + "\n")
    for release in releases:
        folder = out / "bridge" / release.name
        folder.mkdir(parents=True)
        for file in release.glob("espnow2mqtt-bridge-*.ota.bin"):
            shutil.copy(file, folder)


if __name__ == "__main__":
    match sys.argv[1:]:
        case ["--matrix"]:
            print(json.dumps(list(BUILDS)))
        case ["build", name, out] if name in BUILDS:
            compile_build(BUILDS[name], Path(out))
        case ["manifests", folder]:
            write_manifests(Path(folder))
        case ["site", out, *releases] if releases:
            write_site(Path(out), [Path(release) for release in releases])
        case _:
            sys.exit(__doc__)
