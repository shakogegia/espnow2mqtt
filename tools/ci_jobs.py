#!/usr/bin/env python3
"""Picks the CI jobs that a change can affect.

  tools/ci_jobs.py                 all jobs, which main and releases need
  tools/ci_jobs.py --since <ref>   the ones for what changed since the branch left <ref>

Prints lines for GITHUB_OUTPUT with the matrices of ci.yml. On a branch, one chip
stands for all of them. To add a build, add it to FIRMWARE. A branch that changes
this file runs every job, so the new one runs before it is merged.
"""

from dataclasses import dataclass
from fnmatch import fnmatch
import json
import subprocess
import sys


@dataclass(frozen=True)
class Job:
    target: str  # for make
    tools: str
    paths: tuple[str, ...]  # * also matches slashes
    only_main: bool = False


LIBRARY = "lib/*"
BRIDGE = (LIBRARY, "components/espnow2mqtt/*", "firmware/*.yaml")

TESTS = [
    Job("test", "", (LIBRARY, "test/host/*", "tools/*.cpp", "tools/check_vectors.py", "tools/ota.py",
                    "test/tools/*")),
    Job("bridge-sim", "", (LIBRARY, "components/espnow2mqtt/*", "test/*")),
    Job("test-yaml", "", ("components/*", "firmware/*.yaml", "examples/esphome/*", "test/esphome/*")),
    Job("test-ha", "", (LIBRARY, "home-assistant/*", "custom_components/*", "tools/*")),
    Job("test-page", "", ("home-assistant/page/*", "home-assistant/tests/requirements.txt",
                         "custom_components/*", "tools/simulate_bridge.py")),
    Job("test-enclosure", "", ("enclosure/*", "test/enclosure/*")),
]

FIRMWARE = [
    Job("bridge", "esphome", BRIDGE),
    *(Job(f"bridge CHIP={chip}", "esphome", BRIDGE, only_main=True)
      for chip in ("esp32s3", "esp32c3", "esp32c6", "esp32s31")),
    Job("installer CHIP=esp32c3", "esphome", BRIDGE),
    *(Job(f"installer CHIP={chip}", "esphome", BRIDGE, only_main=True)
      for chip in ("esp32", "esp32s2", "esp32s3", "esp32c2", "esp32c5", "esp32c6", "esp32c61")),
    Job("esphome-examples", "esphome",
        (LIBRARY, "components/espnow2mqtt_device/*", "examples/esphome/*",
         "test/esphome/*.yaml")),
    Job("examples", "platformio", (LIBRARY, "examples/*.cpp", "examples/*.ini")),
    Job("target", "platformio", (LIBRARY, "test/target/*")),
    Job("test-esp8266", "platformio-esp8266", (LIBRARY, "test/esp8266/*", "test/host/*")),
    Job("examples-esp8266", "platformio-esp8266", (LIBRARY, "examples/*.cpp", "examples/*.ini")),
    Job("esphome-esp8266", "esphome-esp8266",
        (LIBRARY, "components/espnow2mqtt_device/*", "examples/esphome/*", "test/esphome/*.yaml")),
]

# A change to these can break any job.
EVERY_JOB = ("Makefile",)
EVERY_CHIP = (".github/workflows/ci.yml", "tools/ci_jobs.py")


def matches(files: list[str], patterns: tuple[str, ...]) -> bool:
    return any(fnmatch(file, pattern) for file in files for pattern in patterns)


def pick(jobs: list[Job], files: list[str] | None) -> list[dict[str, str]]:
    if files is not None and not matches(files, EVERY_CHIP):
        jobs = [
            job for job in jobs
            if not job.only_main and matches(files, job.paths + EVERY_JOB)
        ]
    return [{"target": job.target, "tools": job.tools} for job in jobs]


def main() -> None:
    match sys.argv[1:]:
        case []:
            files = None
        case ["--since", ref]:
            files = subprocess.run(
                ["git", "diff", "--name-only", "--no-renames", f"{ref}...HEAD"],
                check=True, capture_output=True, text=True,
            ).stdout.splitlines()
        case _:
            sys.exit(__doc__)
    print(f"tests={json.dumps(pick(TESTS, files))}")
    print(f"firmware={json.dumps(pick(FIRMWARE, files))}")


if __name__ == "__main__":
    main()
