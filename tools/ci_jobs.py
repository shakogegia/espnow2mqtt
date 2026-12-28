#!/usr/bin/env python3
"""Picks the CI jobs that a change can affect.

  tools/ci_jobs.py                 all jobs
  tools/ci_jobs.py --release       the same with all firmware, as for a new version
  tools/ci_jobs.py --since <ref>   the ones for what changed since the branch left <ref>
  tools/ci_jobs.py --main <ref>    the same for every chip, or all jobs if HEAD is a new version

Prints lines for GITHUB_OUTPUT with the matrices of ci.yml, and with what its caches
depend on. On a branch, one chip stands for all of them. To add a build, add it to
FIRMWARE. A branch that changes this file runs every job, so the new one runs before
it is merged.
"""

from dataclasses import dataclass
from fnmatch import fnmatch
import hashlib
import json
import re
import subprocess
import sys

from firmware import BUILDS
from version import ROOT, to_release


@dataclass(frozen=True)
class Job:
    target: str  # for make
    tools: str  # the compilers that it needs, which ci.yml keeps in a cache
    paths: tuple[str, ...]  # * also matches slashes
    only_main: bool = False
    # Jobs with the same word here run as one job, which compiles the library once
    together: str = ""
    venv: str = ""  # the Python packages that it installs under build/, which ci.yml keeps too
    apt: str = ""
    pip: str = ""


LIBRARY = "lib/*"
EXAMPLES = (LIBRARY, "examples/*.cpp", "examples/*.ini")
BRIDGE = (LIBRARY, "components/espnow2mqtt/*", "firmware/*.yaml")

TESTS = [
    # Without cryptography, make test skips the check of the protocol's test vectors.
    Job(
        "test",
        "",
        (
            LIBRARY,
            "test/host/*",
            "tools/*.cpp",
            "tools/check_vectors.py",
            "tools/ota.py",
            "custom_components/espnow2mqtt/firmware.py",
            "test/tools/*",
        ),
        together="host",
        pip="cryptography",
    ),
    Job("bridge-sim", "", (LIBRARY, "components/espnow2mqtt/*", "test/*"), together="host"),
    Job(
        "device-sim",
        "",
        (
            LIBRARY,
            "components/espnow2mqtt_device/*",
            "test/device_component/*",
            "test/host/check.*",
        ),
        together="host",
    ),
    Job(
        "test-entities",
        "",
        (
            LIBRARY,
            "components/espnow2mqtt_device/*",
            "test/entities/*",
            "test/device_component/world.h",
            "test/host/check.*",
        ),
        together="host",
        venv="esphome",
    ),
    Job("test-versions", "", (LIBRARY, "test/versions/*", "test/host/check.*"), together="host"),
    # It compiles ESPHome's own preferences for the ESP8266.
    Job(
        "test-esp8266-flash",
        "",
        (
            LIBRARY,
            "components/espnow2mqtt_device/preferences_port.h",
            "test/esp8266_flash/*",
            "test/host/check.*",
        ),
        together="host",
        venv="esphome",
    ),
    # It also tries the config of each guide.
    Job(
        "test-yaml",
        "",
        (
            "components/*",
            "firmware/*.yaml",
            "examples/esphome/*",
            "test/esphome/*",
            "docs/battery.md",
            "docs/boards.md",
            "docs/button-automation.md",
            "docs/device-actions.md",
            "docs/esphome.md",
            "docs/relay.md",
            "docs/sensor.md",
            "docs/types.md",
            "docs/test/configs/*",
            "docs/.vitepress/theme/networkParts.json",
        ),
        venv="esphome",
    ),
    # One of its bridges is the real component, on a USB cable.
    Job(
        "test-ha",
        "",
        (
            LIBRARY,
            "home-assistant/*",
            "custom_components/*",
            "tools/*",
            "components/espnow2mqtt/*",
            "test/bridge_component/*",
            "test/host/*",
        ),
        venv="ha",
        apt="mosquitto",
    ),
    # The runner has Chrome already.
    Job(
        "test-page",
        "",
        (
            "home-assistant/page/*",
            "custom_components/*",
            "tools/simulate_bridge.py",
            "tools/ota.py",
        ),
        venv="page",
        apt="mosquitto",
    ),
    Job("test-enclosure", "", ("enclosure/*", "test/enclosure/*"), apt="openscad"),
]

# What decides the packages of each venv. A cache is for one value of it.
VENVS = {
    "esphome": ("Makefile", r"(?m)^ESPHOME_VERSION := .*$"),
    "ha": ("home-assistant/tests/requirements.txt", r"(?s).*"),
    "page": ("home-assistant/page/requirements.txt", r"(?s).*"),
}

FIRMWARE = [
    # The slowest one, so it starts first.
    Job(
        "esphome-examples",
        "esphome",
        (LIBRARY, "components/espnow2mqtt_device/*", "examples/esphome/*", "test/esphome/*.yaml"),
    ),
    Job("bridge", "esphome", BRIDGE),
    # The original ESP32 has a serial port, the S2 emulates one, and the C3 has a chip for it.
    Job("bridge-usb CHIP=esp32c3", "esphome", BRIDGE),
    *(
        Job(f"bridge-usb CHIP={chip}", "esphome", BRIDGE, only_main=True)
        for chip in ("esp32", "esp32s2")
    ),
    Job("bridge-ethernet", "esphome", BRIDGE, only_main=True),
    *(
        Job(f"bridge CHIP={chip}", "esphome", BRIDGE, only_main=True)
        for chip in ("esp32s3", "esp32c3", "esp32c6", "esp32s31")
    ),
    # One job for each board, because all of them in one job take 8 minutes.
    Job("examples BOARDS=esp32-c3", "platformio", EXAMPLES),
    *(
        Job(f"examples BOARDS={board}", "platformio", EXAMPLES, only_main=True)
        for board in ("esp32", "esp32-s2", "esp32-s3", "esp32-c5", "esp32-c6")
    ),
    Job("target", "platformio", (LIBRARY, "test/target/*")),
    # QEMU emulates the ESP8266's processor.
    Job(
        "test-esp8266",
        "platformio-esp8266",
        (LIBRARY, "test/esp8266/*", "test/host/*"),
        apt="qemu-system-misc",
    ),
    Job("examples-esp8266", "platformio-esp8266", EXAMPLES),
    Job(
        "esphome-esp8266",
        "esphome-esp8266",
        (LIBRARY, "components/espnow2mqtt_device/*", "examples/esphome/*", "test/esphome/*.yaml"),
    ),
]

# The firmware of the browser installer. A release publishes these files, so the commit
# of a new version builds all of them. Other commits build the ones below.
FIRMWARE_TOOL = ("tools/firmware.py", "tools/version.py")
DEVICE = (LIBRARY, "components/espnow2mqtt_device/*")


@dataclass(frozen=True)
class Installer:
    build: str
    main: tuple[str, ...]  # a change to these builds it on main
    branch: tuple[str, ...] = ()  # and these on a branch, where other jobs compile the rest of main


INSTALLERS = [
    # The bridge for each chip. On a branch, the C3 stands for all of them.
    *(
        Installer(
            name, BRIDGE + FIRMWARE_TOOL, BRIDGE + FIRMWARE_TOOL if build.chip == "esp32c3" else ()
        )
        for name, build in BUILDS.items()
        if build.product == "bridge" and build.serial != "uart"
    ),
    # One build of each other config. On a branch, make bridge-usb and the installer of the C3
    # compile the same code, so these wait for a change to their own config.
    Installer(
        "bridge-esp32c3-uart",
        BRIDGE + FIRMWARE_TOOL,
        ("firmware/bridge-installer*", *FIRMWARE_TOOL),
    ),
    Installer(
        "bridge-usb-esp32c3-uart", BRIDGE + FIRMWARE_TOOL, ("firmware/bridge-usb*", *FIRMWARE_TOOL)
    ),
    # The boards with a network socket differ only in their pins
    Installer(
        "bridge-ethernet-wt32-eth01",
        BRIDGE + FIRMWARE_TOOL,
        ("firmware/bridge-ethernet-*", "firmware/bridge-installer-*", *FIRMWARE_TOOL),
    ),
    # The sensor has code of its own, in firmware/sensor_parts.h, that uses the component.
    *(
        Installer(
            f"sensor-{chip}",
            (*DEVICE, "firmware/sensor*", *FIRMWARE_TOOL),
            ("components/espnow2mqtt_device/*", "firmware/sensor*", *FIRMWARE_TOOL),
        )
        for chip in ("esp32c3", "esp8266")
    ),
    # The test device is an example, which make esphome-examples and make esphome-esp8266 compile.
    Installer(
        "test-device-esp32c3",
        (
            *DEVICE,
            "firmware/test-device-esp32.yaml",
            "examples/esphome/test-device.yaml",
            *FIRMWARE_TOOL,
        ),
        ("firmware/test-device-esp32.yaml", *FIRMWARE_TOOL),
    ),
    Installer(
        "test-device-esp8266",
        (
            *DEVICE,
            "firmware/test-device-esp8266.yaml",
            "examples/esphome/esp8266.yaml",
            *FIRMWARE_TOOL,
        ),
        ("firmware/test-device-esp8266.yaml", *FIRMWARE_TOOL),
    ),
]

# A change to these can break any job.
EVERY_JOB = ("Makefile",)
EVERY_CHIP = (".github/workflows/ci.yml", "tools/ci_jobs.py")


def matches(files: list[str], patterns: tuple[str, ...]) -> bool:
    return any(fnmatch(file, pattern) for file in files for pattern in patterns)


def venv_key(venv: str) -> str:
    """Return a word that changes when the packages of a venv do."""
    file, pattern = VENVS[venv]
    found = re.search(pattern, (ROOT / file).read_text())
    return f"{venv}-{hashlib.sha256(found.group().encode()).hexdigest()[:16]}"


def tools_key() -> str:
    """Return a word that changes when the compilers and frameworks do.

    ESPHome's version decides the ones of ESPHome, and the platformio.ini files pin the others.
    """
    pins = [re.search(VENVS["esphome"][1], (ROOT / "Makefile").read_text()).group()]
    pins += [file.read_text() for file in sorted(ROOT.glob("*/*/platformio.ini"))]
    return hashlib.sha256("\n".join(pins).encode()).hexdigest()[:16]


def objects_key() -> str:
    """Return a word that changes when most of what a firmware build compiles does.

    That is ESP-IDF, whose files depend on its version and its options. Other changes only
    make ccache compile a few files again.
    """
    options = [file.read_text() for file in sorted((ROOT / "firmware").glob("*.yaml"))]
    for file in sorted((ROOT / "components").glob("**/*.py")):
        options += [line for line in file.read_text().splitlines() if "sdkconfig" in line]
    return hashlib.sha256("\n".join([tools_key(), *options]).encode()).hexdigest()[:16]


def pick(jobs: list[Job], files: list[str] | None, main: bool) -> list[dict[str, str]]:
    if files is not None and not matches(files, EVERY_CHIP):
        jobs = [
            job
            for job in jobs
            if (main or not job.only_main) and matches(files, job.paths + EVERY_JOB)
        ]
    rows: dict[str, list[Job]] = {}
    for job in jobs:
        rows.setdefault(job.together or job.target, []).append(job)

    def words(values: list[str]) -> str:
        return " ".join(dict.fromkeys(value for value in values if value))

    picked = []
    for row in rows.values():
        tools = words([job.tools for job in row])
        venv = words([job.venv for job in row]) or (
            "esphome" if tools.startswith("esphome") else ""
        )
        picked.append(
            {
                "target": words([job.target for job in row]),
                "tools": tools,
                "venv": venv,
                "venv_key": venv_key(venv) if venv else "",
                "apt": words([job.apt for job in row]),
                "pip": words([job.pip for job in row]),
            }
        )
    return picked


def pick_installer(files: list[str] | None, main: bool, release: bool) -> list[dict[str, str]]:
    """Return the builds of the installer's firmware, as one job for each chip."""
    if files is None and release:
        builds = list(BUILDS)
    elif files is None or matches(files, EVERY_CHIP):
        builds = [installer.build for installer in INSTALLERS]
    else:
        builds = [
            installer.build
            for installer in INSTALLERS
            if matches(files, (installer.main if main else installer.branch) + EVERY_JOB)
            and (main or installer.branch)
        ]
    chips: dict[str, list[str]] = {}
    for name in builds:
        chips.setdefault(BUILDS[name].chip, []).append(name)
    return [
        {
            "chip": chip,
            "builds": " ".join(names),
            "tools": "esphome-esp8266" if chip == "esp8266" else "esphome",
            "venv_key": venv_key("esphome"),
        }
        for chip, names in chips.items()
    ]


def changed_since(ref: str) -> list[str]:
    return subprocess.run(
        ["git", "diff", "--name-only", "--no-renames", f"{ref}...HEAD"],
        check=True,
        capture_output=True,
        text=True,
    ).stdout.splitlines()


def main() -> None:
    on_main = "--main" in sys.argv
    release = "--release" in sys.argv
    new_version = False
    match sys.argv[1:]:
        case [] | ["--release"]:
            files = None
        case ["--since", ref]:
            files = changed_since(ref)
        case ["--main", ref]:
            new_version = bool(to_release())
            files = None if new_version else changed_since(ref)
        case _:
            sys.exit(__doc__)
    print(f"tests={json.dumps(pick(TESTS, files, on_main))}")
    print(f"firmware={json.dumps(pick(FIRMWARE, files, on_main))}")
    print(f"installer={json.dumps(pick_installer(files, on_main, release or new_version))}")
    print(f"tools={tools_key()}")
    print(f"objects={objects_key()}")
    # How many firmware jobs run at the same time. A new version takes all runners that it
    # can get. Other runs leave some for the next push, and for a release that starts later.
    print(f"parallel={50 if release or new_version else 4}")
    # The commit of a new version, for which ci.yml stops the older runs on main
    print(f"new_version={json.dumps(new_version)}")


if __name__ == "__main__":
    main()
