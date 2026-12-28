"""Which version of ESPHome and Home Assistant the weekly tests try.

python3 test/tools/test_next_versions.py
"""

from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import next_versions as nv


def releases(*versions: str, yanked: tuple[str, ...] = ()) -> dict[str, list[dict]]:
    return {v: [{"yanked": v in yanked}] for v in versions}


class NextVersions(unittest.TestCase):
    def test_the_newest_one_counts_and_not_the_last_in_the_list(self):
        self.assertEqual(nv.newest(releases("2026.12.10", "2026.12.9", "2026.2.0")), "2026.12.10")

    def test_a_beta_comes_before_its_release(self):
        self.assertEqual(
            nv.newest(releases("2026.12.2", "2027.1.0b2", "2027.1.0b10")), "2027.1.0b10"
        )
        self.assertEqual(nv.newest(releases("2027.1.0b3", "2027.1.0")), "2027.1.0")

    def test_it_skips_what_nobody_can_install(self):
        found = releases("0.1", "2026.12.2", "2026.12.3", yanked=("2026.12.3",))
        self.assertEqual(nv.newest({**found, "2027.1.0": []}), "2026.12.2")

    def test_it_finds_the_versions_of_the_tests(self):
        for package in nv.PINNED:
            self.assertIsNotNone(nv.order(nv.pinned(package)), package)


if __name__ == "__main__":
    unittest.main()
