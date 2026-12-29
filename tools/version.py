#!/usr/bin/env python3
"""The project's version, which several files repeat.

tools/version.py                checks that they agree, and prints it
tools/version.py 0.2.0          sets it everywhere, and says if it brings devices
                                something new since the last release
tools/version.py --notes        prints the changelog of this version, or fails
                                if the changelog has no dated section for it
tools/version.py --to-release   prints it if this commit releases it: the commit sets
                                it, the changelog has that section, and there is no
                                tag on GitHub yet
"""

import json
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
VERSION = r"\d+\.\d+\.\d+"

# In each file, the version is what the group matches.
PLACES = {
    "lib/espnow2mqtt/library.json": rf'"version": "({VERSION})"',
    "lib/espnow2mqtt/library.properties": rf"(?m)^version=({VERSION})$",
    "lib/espnow2mqtt/src/espnow2mqtt/protocol.h": rf'kLibraryVersion\[\] = "({VERSION})"',
    "docs/arduino.md": rf"shakogegia/espnow2mqtt@\^({VERSION})",
    "custom_components/espnow2mqtt/manifest.json": rf'"version": "({VERSION})"',
    "test/host/test_bridge.cpp": rf'"sw_version":"({VERSION})"\}},\)',
    "test/host/test_discovery.cpp": rf'"sw_version":"({VERSION})"\}},\)',
}

# The integration offers a new version for devices only if it changed one of these files
DEVICE_VERSION = "custom_components/espnow2mqtt/const.py"
LIBRARY = "lib/espnow2mqtt/src"
DEVICE_FILES = (
    LIBRARY,
    "components/espnow2mqtt_device",
    "firmware/sensor*",
    "firmware/test-device*",
)
BRIDGE_ONLY = (
    "backup.*", "bridge*", "channels.*", "command_queue.h", "discovery.*",
    "links.*", "loss_meter.h", "ownership.*", "usb_link.*",
)  # fmt: skip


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


def changes_devices(since: str, root: Path = ROOT) -> bool:
    """Return if firmware of a device would be different from that of an earlier version."""
    tag = f"refs/tags/v{since}"
    known = ["git", "rev-parse", "-q", "--verify", tag]
    if subprocess.run(known, cwd=root, stdout=subprocess.DEVNULL).returncode:
        fetch = ["git", "fetch", "-q", "--no-tags", "origin", f"{tag}:{tag}"]
        if subprocess.run(fetch, cwd=root).returncode:
            sys.exit(f"Can't get the tag v{since}, to see what changed since then")
    skip = [f":(exclude,glob){LIBRARY}/espnow2mqtt/{name}" for name in BRIDGE_ONLY]
    # Each version changes its own number
    diff = ["git", "diff", "-I", "kLibraryVersion", tag, "--", *DEVICE_FILES, *skip]
    return bool(subprocess.run(diff, cwd=root, check=True, capture_output=True).stdout)


def set_version(version: str) -> None:
    if not re.fullmatch(VERSION, version):
        sys.exit(f"{version} is not a version like 0.2.0")
    before = check()
    if version != before and changes_devices(before):
        path = ROOT / DEVICE_VERSION
        line = r'(?m)^(DEVICE_VERSION: Final = )".*"$'
        path.write_text(re.sub(line, rf'\g<1>"{version}"', path.read_text()))
        print("It has something new for devices")
    for name, pattern in PLACES.items():
        path = ROOT / name

        def swap(match: re.Match[str]) -> str:
            start, end = match.span(1)
            text = match.string
            return text[match.start() : start] + version + text[end : match.end()]

        path.write_text(re.sub(pattern, swap, path.read_text()))
    check()


def find_notes(version: str) -> str | None:
    text = (ROOT / "CHANGELOG.md").read_text()
    heading = rf"(?m)^## \[{re.escape(version)}\] - \d{{4}}-\d{{2}}-\d{{2}}\n"
    if not (match := re.search(heading, text)):
        return None
    # Up to the next version, or the links at the end
    return re.split(r"(?m)^(?:## |\[[^\]]+\]: )", text[match.end() :])[0].strip()


def notes(version: str) -> str:
    if (text := find_notes(version)) is None:
        sys.exit(f"CHANGELOG.md has no section '## [{version}] - <date>'")
    return text


def to_release() -> str | None:
    version = check()
    # Commits that follow on main have the same version. They would build the same
    # firmware again, and could overtake the release.
    before = subprocess.run(
        ["git", "show", "HEAD^:lib/espnow2mqtt/library.json"],
        cwd=ROOT,
        check=True,
        capture_output=True,
        text=True,
    ).stdout
    if json.loads(before)["version"] == version or find_notes(version) is None:
        return None
    # git exits with 2 if there is no such tag, and with another code if it can't tell.
    result = subprocess.run(
        ["git", "ls-remote", "--exit-code", "--tags", "origin", f"refs/tags/v{version}"],
        cwd=ROOT,
        stdout=subprocess.DEVNULL,
    ).returncode
    if result not in (0, 2):
        sys.exit(f"Can't see whether v{version} has a tag")
    return version if result == 2 else None


if __name__ == "__main__":
    match sys.argv[1:]:
        case []:
            print(check())
        case ["--notes"]:
            print(notes(check()))
        case ["--to-release"]:
            print(to_release() or "")
        case [new] if not new.startswith("-"):
            set_version(new)
            print(new)
        case _:
            sys.exit(__doc__)
