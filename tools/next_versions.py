#!/usr/bin/env python3
"""Prints which ESPHome and Home Assistant come next, betas included.

  tools/next_versions.py         only versions that are newer than the ones in the tests
  tools/next_versions.py --any   the newest ones, also if the tests use them already

Prints lines for GITHUB_OUTPUT. A version is empty if there is nothing to try.
"""

import json
from pathlib import Path
import re
import sys
import urllib.request

ROOT = Path(__file__).resolve().parent.parent
VERSION = re.compile(r"(\d+)\.(\d+)\.(\d+)(?:b(\d+))?")

# The file with the version that the tests use, for each package on PyPI
PINNED = {
    "esphome": ("Makefile", r"(?m)^ESPHOME_VERSION := (\S+)$"),
    "homeassistant": ("home-assistant/page/requirements.txt", r"(?m)^homeassistant==(\S+)$"),
}


def order(version: str) -> tuple[int, ...] | None:
    """Return what sorts the versions. A beta comes before its release."""
    if not (found := VERSION.fullmatch(version)):
        return None
    year, month, patch, beta = found.groups()
    return int(year), int(month), int(patch), int(beta) if beta else sys.maxsize


def newest(releases: dict[str, list[dict]]) -> str:
    """Return the newest version that people can install."""
    usable = [v for v, files in releases.items() if any(not f["yanked"] for f in files)]
    return max((v for v in usable if order(v)), key=order)


def pinned(package: str) -> str:
    name, pattern = PINNED[package]
    return re.search(pattern, (ROOT / name).read_text())[1]


def main() -> None:
    for package in PINNED:
        with urllib.request.urlopen(f"https://pypi.org/pypi/{package}/json", timeout=60) as answer:
            version = newest(json.load(answer)["releases"])
        is_new = order(version) > order(pinned(package))
        print(f"{package}={version if is_new or '--any' in sys.argv[1:] else ''}")


if __name__ == "__main__":
    main()
