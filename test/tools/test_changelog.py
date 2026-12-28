"""How tools/changelog.py puts the files in changes/ into the changelog."""

from itertools import pairwise
from pathlib import Path
import re
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import changelog  # noqa: E402
from version import VERSION, check  # noqa: E402

BEFORE = """# Changelog

## [Unreleased]

Update the bridge.

### Fixed

- Old fix

## [0.1.0] - 2026-01-01

First.

[Unreleased]: https://example.com/r/compare/v0.1.0...HEAD
[0.1.0]: https://example.com/r/releases/tag/v0.1.0
"""

AFTER = """# Changelog

## [Unreleased]

## [0.2.0] - 2026-02-02

Update the bridge.

### Added

- New

### Fixed

- Old fix
- New fix

## [0.1.0] - 2026-01-01

First.

[Unreleased]: https://example.com/r/compare/v0.2.0...HEAD
[0.2.0]: https://example.com/r/compare/v0.1.0...v0.2.0
[0.1.0]: https://example.com/r/releases/tag/v0.1.0
"""


class Release(unittest.TestCase):
    def release(self, text: str, before: str = BEFORE, version: str = "0.2.0") -> str:
        return changelog.release(before, {"changes/a.md": text}, version, "2026-02-02")

    def test_sorts_the_lines_by_kind(self):
        self.assertEqual(self.release("### Fixed\n\n- New fix\n\n### Added\n\n- New\n"), AFTER)

    def test_refuses_what_it_would_lose(self):
        for text in ("- No heading\n", "Intro\n\n### Fixed\n\n- Fix\n", "### Fixes\n\n- Fix\n", ""):
            with self.subTest(text), self.assertRaises(SystemExit):
                self.release(text)

    def test_refuses_a_version_that_exists(self):
        with self.assertRaises(SystemExit):
            self.release("### Fixed\n\n- Fix\n", version="0.1.0")

    def test_the_files_of_this_repo(self):
        changelog.release(
            (ROOT / "CHANGELOG.md").read_text(),
            changelog.read_files() or {"none": "### Fixed\n\n- None\n"},
            "999.0.0",
            "2026-02-02",
        )

    def test_this_repo_has_the_text_of_every_release(self):
        """Each release links to the one before, so a lost one leaves a gap."""
        text = (ROOT / "CHANGELOG.md").read_text()
        body, links = text.split("\n[Unreleased]: ", 1)
        _, *sections = re.split(rf"(?m)^## \[({VERSION})\] - [\d-]+$", body)
        versions = sections[::2]
        self.assertEqual(versions[0], check())
        self.assertEqual(versions[-1], "0.1.0")
        for name, section in zip(versions, sections[1::2]):
            self.assertIn("\n- ", section, f"{name} has no changes")
        compared = re.findall(rf"(?m)^\[({VERSION})\]: .+/compare/v({VERSION})\.\.\.v\1$", links)
        self.assertEqual(compared, list(pairwise(versions)))


if __name__ == "__main__":
    unittest.main()
