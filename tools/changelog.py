#!/usr/bin/env python3
"""Moves the files in changes/ to CHANGELOG.md for a release.

  tools/changelog.py 0.2.0    makes the section for 0.2.0, with today's date

Each change that users notice has a file of its own in changes/, so that two pull
requests never change the same lines. changes/README.md says what is in it.
"""

from datetime import datetime, timezone
from pathlib import Path
import re
import sys

from version import ROOT, VERSION

CHANGELOG = ROOT / "CHANGELOG.md"
CHANGES = ROOT / "changes"
KINDS = ("Security", "Added", "Changed", "Removed", "Fixed")


def paths() -> list[Path]:
    return sorted(path for path in CHANGES.glob("*.md") if path.name != "README.md")


def read_files() -> dict[str, str]:
    return {f"changes/{path.name}": path.read_text() for path in paths()}


def parse(text: str, name: str) -> tuple[str, dict[str, list[str]]]:
    """The text before the first heading, and what is under each heading."""
    intro, *parts = re.split(r"(?m)^### (.+)\n", text)
    found: dict[str, list[str]] = {}
    for kind, body in zip(parts[::2], parts[1::2]):
        if kind not in KINDS:
            sys.exit(f"{name}: '### {kind}' is not one of {', '.join(KINDS)}")
        if body := body.strip():
            found.setdefault(kind, []).append(body)
    return intro.strip(), found


def release(changelog: str, files: dict[str, str], version: str, date: str) -> str:
    if f"## [{version}]" in changelog:
        sys.exit(f"CHANGELOG.md has {version} already")
    match = re.search(r"(?ms)^## \[Unreleased\]\n(.*?)(?=^## \[)", changelog)
    link = re.search(rf"(?m)^\[Unreleased\]: (.+)/compare/v({VERSION})\.\.\.HEAD\n", changelog)
    if not match or not link:
        sys.exit("CHANGELOG.md has no section or no link for Unreleased")

    intro, changes = parse(match[1], "CHANGELOG.md")
    for name, text in files.items():
        extra, found = parse(text, name)
        if extra or not found:
            sys.exit(f"{name}: put the lines under a heading, such as '### Fixed'")
        for kind, bodies in found.items():
            changes.setdefault(kind, []).extend(bodies)
    if not changes:
        sys.exit("There is nothing to release")

    parts = [f"## [Unreleased]\n\n## [{version}] - {date}", *([intro] if intro else [])]
    for kind in KINDS:
        if kind in changes:
            parts += [f"### {kind}", "\n".join(changes[kind])]
    repo, last = link[1], link[2]
    links = (
        f"[Unreleased]: {repo}/compare/v{version}...HEAD\n"
        f"[{version}]: {repo}/compare/v{last}...v{version}\n"
    )
    return (
        changelog[: match.start()]
        + "\n\n".join(parts)
        + "\n\n"
        + changelog[match.end() : link.start()]
        + links
        + changelog[link.end() :]
    )


if __name__ == "__main__":
    if len(sys.argv) != 2 or not re.fullmatch(VERSION, sys.argv[1]):
        sys.exit(__doc__)
    CHANGELOG.write_text(
        release(
            CHANGELOG.read_text(),
            read_files(),
            sys.argv[1],
            datetime.now(timezone.utc).strftime("%Y-%m-%d"),
        )
    )
    for path in paths():
        path.unlink()
