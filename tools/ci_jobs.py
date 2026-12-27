#!/usr/bin/env python3
"""Picks the CI jobs that a change can affect.

  tools/ci_jobs.py                 all jobs
  tools/ci_jobs.py --release       the same with all firmware, as for a new version
  tools/ci_jobs.py --since <ref>   the ones for what changed since the branch left <ref>
  tools/ci_jobs.py --main <ref>    the same for every chip, or all jobs if HEAD is a new version

Prints lines for GITHUB_OUTPUT with the matrices of ci.yml. On a branch, one chip
stands for all of them. To add a build, add it to FIRMWARE. A branch that changes
this file runs every job, so the new one runs before it is merged.
"""

from dataclasses import dataclass
from fnmatch import fnmatch
import json
import subprocess
import sys

from firmware import BUILDS
from version import to_release


@dataclass(frozen=True)
class Job:
    target: str  # for make
    tools: str
    paths: tuple[str, ...]  # * also matches slashes
    only_main: bool = False


LIBRARY = "lib/*"
EXAMPLES = (LIBRARY, "examples/*.cpp", "examples/*.ini")
BRIDGE = (LIBRARY, "components/espnow2mqtt/*", "firmware/*.yaml")

TESTS = [
    Job("test", "", (LIBRARY, "test/host/*", "tools/*.cpp", "tools/check_vectors.py", "tools/ota.py",
                    "custom_components/espnow2mqtt/firmware.py", "test/tools/*")),
    Job("bridge-sim", "", (LIBRARY, "components/espnow2mqtt/*", "test/*")),
    Job("device-sim", "", (LIBRARY, "components/espnow2mqtt_device/*", "test/device_component/*",
                          "test/host/check.*")),
    Job("test-entities", "", (LIBRARY, "components/espnow2mqtt_device/*", "test/entities/*",
                             "test/device_component/world.h", "test/host/check.*")),
    Job("test-versions", "", (LIBRARY, "test/versions/*", "test/host/check.*")),
    Job("test-esp8266-flash", "", (LIBRARY, "components/espnow2mqtt_device/preferences_port.h",
                                  "test/esp8266_flash/*", "test/host/check.*")),
    # It also tries the config of each guide.
    Job("test-yaml", "", ("components/*", "firmware/*.yaml", "examples/esphome/*", "test/esphome/*",
                         "docs/esphome.md", "docs/sensor.md", "docs/test/configs/*",
                         "docs/.vitepress/theme/networkParts.json")),
    # One of its bridges is the real component, on a USB cable.
    Job("test-ha", "", (LIBRARY, "home-assistant/*", "custom_components/*", "tools/*", "components/espnow2mqtt/*",
                       "test/bridge_component/*", "test/host/*")),
    Job("test-page", "", ("home-assistant/page/*", "custom_components/*", "tools/simulate_bridge.py",
                         "tools/ota.py")),
    Job("test-enclosure", "", ("enclosure/*", "test/enclosure/*")),
]

FIRMWARE = [
    # The slowest one, so it starts first.
    Job("esphome-examples", "esphome",
        (LIBRARY, "components/espnow2mqtt_device/*", "examples/esphome/*",
         "test/esphome/*.yaml")),
    Job("bridge", "esphome", BRIDGE),
    # The original ESP32 has a serial port, the S2 emulates one, and the C3 has a chip for it.
    Job("bridge-usb CHIP=esp32c3", "esphome", BRIDGE),
    *(Job(f"bridge-usb CHIP={chip}", "esphome", BRIDGE, only_main=True) for chip in ("esp32", "esp32s2")),
    *(Job(f"bridge CHIP={chip}", "esphome", BRIDGE, only_main=True)
      for chip in ("esp32s3", "esp32c3", "esp32c6", "esp32s31")),
    # One job for each board, because all of them in one job take 8 minutes.
    Job("examples BOARDS=esp32-c3", "platformio", EXAMPLES),
    *(Job(f"examples BOARDS={board}", "platformio", EXAMPLES, only_main=True)
      for board in ("esp32", "esp32-s2", "esp32-s3", "esp32-c5", "esp32-c6")),
    Job("target", "platformio", (LIBRARY, "test/target/*")),
    Job("test-esp8266", "platformio-esp8266", (LIBRARY, "test/esp8266/*", "test/host/*")),
    Job("examples-esp8266", "platformio-esp8266", EXAMPLES),
    Job("esphome-esp8266", "esphome-esp8266",
        (LIBRARY, "components/espnow2mqtt_device/*", "examples/esphome/*", "test/esphome/*.yaml")),
]

# The firmware of the browser installer. A release publishes these files, so the commit
# of a new version builds all of them. Other commits on main build one for each chip.
INSTALLER_PATHS = BRIDGE + ("tools/firmware.py",)
INSTALLER_BRANCH = ["bridge-esp32c3"]
INSTALLER_MAIN = [
    name for name, build in BUILDS.items() if build.product == "bridge" and build.serial != "uart"
]

# A change to these can break any job.
EVERY_JOB = ("Makefile",)
EVERY_CHIP = (".github/workflows/ci.yml", "tools/ci_jobs.py")


def matches(files: list[str], patterns: tuple[str, ...]) -> bool:
    return any(fnmatch(file, pattern) for file in files for pattern in patterns)


def pick(jobs: list[Job], files: list[str] | None, main: bool) -> list[dict[str, str]]:
    if files is not None and not matches(files, EVERY_CHIP):
        jobs = [
            job for job in jobs
            if (main or not job.only_main) and matches(files, job.paths + EVERY_JOB)
        ]
    return [{"target": job.target, "tools": job.tools} for job in jobs]


def pick_installer(files: list[str] | None, main: bool, release: bool) -> list[str]:
    if files is None:
        return list(BUILDS) if release or to_release() else INSTALLER_MAIN
    if matches(files, EVERY_CHIP):
        return INSTALLER_MAIN
    if not matches(files, INSTALLER_PATHS + EVERY_JOB):
        return []
    return INSTALLER_MAIN if main else INSTALLER_BRANCH


def changed_since(ref: str) -> list[str]:
    return subprocess.run(
        ["git", "diff", "--name-only", "--no-renames", f"{ref}...HEAD"],
        check=True, capture_output=True, text=True,
    ).stdout.splitlines()


def main() -> None:
    on_main = "--main" in sys.argv
    match sys.argv[1:]:
        case [] | ["--release"]:
            files = None
        case ["--since", ref]:
            files = changed_since(ref)
        case ["--main", ref]:
            files = None if to_release() else changed_since(ref)
        case _:
            sys.exit(__doc__)
    print(f"tests={json.dumps(pick(TESTS, files, on_main))}")
    print(f"firmware={json.dumps(pick(FIRMWARE, files, on_main))}")
    print(f"installer={json.dumps(pick_installer(files, on_main, "--release" in sys.argv))}")


if __name__ == "__main__":
    main()
