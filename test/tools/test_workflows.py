"""What may run where in the workflows, because their tokens can replace a release.

  python3 test/tools/test_workflows.py
"""

from pathlib import Path
import re
import unittest

WORKFLOWS = Path(__file__).resolve().parents[2] / ".github/workflows"

# These run the code of other people, which can read the environment of its step and the job's token
FOREIGN = re.compile(r"\b(pip|npm|npx|pio|make|curl|docker)\b|tools/(package_library|firmware)\.py")


def jobs(workflow: Path) -> dict[str, str]:
    """Return the jobs of a workflow by name, without comments."""
    text = re.sub(r"(?m)^\s*#.*\n", "", workflow.read_text()).split("\njobs:\n")[1]
    parts = re.split(r"(?m)^  (\w+):\n", text)
    return dict(zip(parts[1::2], parts[2::2]))


class Workflows(unittest.TestCase):
    def test_a_job_that_can_write_runs_nothing_from_others(self):
        found = 0
        for workflow in WORKFLOWS.glob("*.yml"):
            before = workflow.read_text().split("\njobs:\n")[0]
            self.assertIn("\npermissions:\n  contents: read\n", before, workflow.name)
            self.assertNotIn(": write", before, workflow.name)
            for name, job in jobs(workflow).items():
                if ": write" not in job:
                    continue
                found += 1
                with self.subTest(f"{workflow.name}: {name}"):
                    self.assertIsNone(FOREIGN.search(job))
                    used = re.findall(r"uses: (\S+)", job)
                    self.assertTrue(all(action.startswith("actions/") for action in used), used)
        self.assertGreater(found, 1)

    def test_a_secret_is_only_in_the_steps_that_need_it(self):
        for workflow in WORKFLOWS.glob("*.yml"):
            for name, job in jobs(workflow).items():
                with self.subTest(f"{workflow.name}: {name}"):
                    before, *steps = re.split(r"(?m)^      - ", job)
                    self.assertNotIn("secrets.", before)
                    for step in steps:
                        if "secrets." in step:
                            self.assertNotIn("pip install", step)

    def test_the_website_build_never_has_the_firmware(self):
        # The build runs npm packages. If the firmware were there, one of them could change what
        # every bridge installs as its next update.
        docs = jobs(WORKFLOWS / "docs.yml")
        self.assertEqual(list(docs), ["build", "firmware", "deploy"])
        self.assertRegex(docs["build"], r"\bnpm run build\b")
        self.assertNotRegex(docs["build"], r"firmware|release")
        self.assertIn("tools/firmware.py site site/firmware", docs["firmware"])
        self.assertIn("test ! -e site/firmware\n", docs["firmware"])
        self.assertNotRegex(docs["firmware"], r"\b(npm|npx|node|pip)\b")
        self.assertIn("    needs: firmware\n", docs["deploy"])
        # Only the job without npm makes what gets deployed
        self.assertNotIn("upload-pages-artifact", docs["build"])
        self.assertIn("upload-pages-artifact", docs["firmware"])


if __name__ == "__main__":
    unittest.main()
