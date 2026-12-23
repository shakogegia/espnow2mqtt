#!/usr/bin/env python3
"""The project's version, which several files repeat.

  tools/version.py                checks that they agree, and prints it
  tools/version.py 0.2.0          sets it everywhere
  tools/version.py --notes        prints the changelog of this version, or fails
                                  if the changelog has no dated section for it
"""

import json
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parent.parent
VERSION = r"\d+\.\d+\.\d+"

# In each file, the version is what the group matches.
PLACES = {
    "lib/espnow2mqtt/library.json": rf'"version": "({VERSION})"',
    "lib/espnow2mqtt/library.properties": rf"(?m)^version=({VERSION})$",
    "lib/espnow2mqtt/src/espnow2mqtt/protocol.h": rf'kLibraryVersion\[\] = "({VERSION})"',
    "custom_components/espnow2mqtt/manifest.json": rf'"version": "({VERSION})"',
    "test/host/test_bridge.cpp": rf'"sw_version":"({VERSION})"\}},\)',
    "test/host/test_discovery.cpp": rf'"sw_version":"({VERSION})"\}},\)',
}


def versions() -> dict[str, set[str]]:
    return {
        name: set(re.findall(pattern, (ROOT / name).read_text()))
        for name, pattern in PLACES.items()
    }


def check() -> str:
    found = versions()
    version = json.loads((ROOT / "lib/espnow2mqtt/library.json").read_text())["version"]
    wrong = {name: sorted(v) for name, v in found.items() if v != {version}}
    if wrong:
        lines = [f"  {name}: {', '.join(v) or 'none'}" for name, v in wrong.items()]
        sys.exit(f"library.json has version {version}, but these files don't:\n" + "\n".join(lines))
    return version


def set_version(version: str) -> None:
    if not re.fullmatch(VERSION, version):
        sys.exit(f"{version} is not a version like 0.2.0")
    for name, pattern in PLACES.items():
        path = ROOT / name

        def swap(match: re.Match[str]) -> str:
            start, end = match.span(1)
            text = match.string
            return text[match.start() : start] + version + text[end : match.end()]

        path.write_text(re.sub(pattern, swap, path.read_text()))
    check()


def notes(version: str) -> str:
    text = (ROOT / "CHANGELOG.md").read_text()
    heading = rf"(?m)^## \[{re.escape(version)}\] - \d{{4}}-\d{{2}}-\d{{2}}\n"
    if not (match := re.search(heading, text)):
        sys.exit(f"CHANGELOG.md has no section '## [{version}] - <date>'")
    # Up to the next version, or the links at the end
    return re.split(r"(?m)^(?:## |\[[^\]]+\]: )", text[match.end() :])[0].strip()


if __name__ == "__main__":
    match sys.argv[1:]:
        case []:
            print(check())
        case ["--notes"]:
            print(notes(check()))
        case [new] if not new.startswith("-"):
            set_version(new)
            print(new)
        case _:
            sys.exit(__doc__)
