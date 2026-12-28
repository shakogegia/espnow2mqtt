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

    def test_the_signing_key_is_only_where_nothing_from_others_runs(self):
        for workflow in WORKFLOWS.glob("*.yml"):
            for name, job in jobs(workflow).items():
                if (workflow.name, name) != ("release.yml", "sign"):
                    self.assertNotRegex(job, r"SIGNING_KEY|environment: firmware-signing")
        release = jobs(WORKFLOWS / "release.yml")
        sign = release["sign"]
        self.assertIsNone(FOREIGN.search(sign))
        self.assertTrue(all(u.startswith("actions/") for u in re.findall(r"uses: (\S+)", sign)))
        # Only main can use what is in this environment
        self.assertIn("    environment: firmware-signing\n", sign)
        self.assertEqual(sign.count("secrets."), 1)
        self.assertIn("run: tools/sign_firmware.py sign firmware-to-sign\n", sign)
        # The signed files are the ones that get published, and nobody changed them on the way
        self.assertIn("          name: signed-firmware\n", sign)
        self.assertIn("          name: signed-firmware\n", release["package"])
        self.assertNotIn("firmware-*", release["package"])
        before = release["release"].split("gh release create")[0]
        self.assertIn("files: ${{ steps.sums.outputs.files }}\n", sign)
        self.assertIn("FILES: ${{ needs.sign.outputs.files }}\n", before)
        self.assertIn('echo "$FILES" | (cd dist && sha256sum --check --strict --quiet)\n', before)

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

    def test_a_release_stops_the_older_run_on_main_through_its_group(self):
        ci = (WORKFLOWS / "ci.yml").read_text()
        room = (WORKFLOWS / "room.yml").read_text()
        release = "startsWith(github.event.head_commit.message, 'Release ')"
        # A run of CI on main is in the group CI-push-refs/heads/main, unless it is a release
        self.assertTrue(ci.startswith("name: CI\n"))
        self.assertIn(
            "  group: ${{ github.workflow }}-${{ github.event_name }}-${{ github.ref == 'refs/heads/main' && "
            + release
            + " && github.sha || github.ref }}\n",
            ci,
        )
        self.assertIn("  cancel-in-progress: ${{ github.ref != 'refs/heads/main' }}\n", ci)
        # Only a release joins that group, and it cancels what is there
        self.assertIn("\non:\n  push:\n    branches: [main]\n", room)
        self.assertIn(
            "  group: ${{ "
            + release
            + " && 'CI-push-refs/heads/main' || format('room-{0}', github.sha) }}\n"
            "  cancel-in-progress: true\n",
            room,
        )
        self.assertIn("    if: " + release + "\n", jobs(WORKFLOWS / "room.yml")["room"])

    def test_a_release_starts_the_runs_of_branches_that_it_stopped(self):
        room = jobs(WORKFLOWS / "ci.yml")["room"]
        resume = jobs(WORKFLOWS / "release.yml")["resume"]
        # Both go by the title of the commit, so that nothing stops without a start
        stops = "        if: startsWith(github.event.head_commit.message, 'Release ')\n"
        self.assertIn(
            stops + "        env:\n          GH_TOKEN: ${{ github.token }}\n"
            "        run: tools/ci_runs.py pause | tee paused-runs.txt\n",
            room,
        )
        self.assertIn(
            stops + "        with:\n          name: paused-runs\n          path: paused-runs.txt\n",
            room,
        )
        self.assertIn(
            "      startsWith(github.event.workflow_run.head_commit.message, 'Release ')\n", resume
        )
        # Also after a failure, and the release never fails because of it
        self.assertIn(
            "    needs: [check, sign, package, release]\n    if: >-\n      always() &&\n", resume
        )
        self.assertIn("    continue-on-error: true\n", re.sub(r" +#.*", "", resume))
        self.assertIn("          run-id: ${{ github.event.workflow_run.id }}\n", resume)
        self.assertIn("          name: paused-runs\n          path: paused\n", resume)
        self.assertIn("xargs tools/ci_runs.py resume < paused/paused-runs.txt\n", resume)


if __name__ == "__main__":
    unittest.main()
