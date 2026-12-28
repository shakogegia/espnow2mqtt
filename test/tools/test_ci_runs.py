"""Which runs tools/ci_runs.py stops for a release, and which it starts again.

python3 test/tools/test_ci_runs.py
"""

from pathlib import Path
import sys
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import ci_runs  # noqa: E402

REPO = "someone/espnow2mqtt"


def run(run_id, branch, sha="abc", status="queued", conclusion=None, repo=REPO):
    return {
        "id": run_id, "head_branch": branch, "head_sha": sha, "status": status,
        "conclusion": conclusion, "head_repository": {"full_name": repo},
    }  # fmt: skip


class GitHub:
    """What the API answers, and what the tool posted to it."""

    def __init__(self, runs, heads=None, refuses=()):
        self.runs = {r["id"]: r for r in runs}
        self.heads = heads or {}
        self.refuses = refuses
        self.posted = []

    def __call__(self, path, post=False):
        if post:
            self.posted.append(path.removeprefix(f"repos/{REPO}/actions/runs/"))
            return None if self.posted[-1] in self.refuses else {}
        if "/workflows/ci.yml/runs?" in path:
            status = path.split("status=")[1].split("&")[0]
            assert "event=push" in path
            return {"workflow_runs": [r for r in self.runs.values() if r["status"] == status]}
        if "/actions/runs/" in path:
            return self.runs.get(int(path.rsplit("/", 1)[1]))
        branch = path.split("/git/ref/heads/")[1]
        return {"object": {"sha": self.heads[branch]}} if branch in self.heads else None


class Runs(unittest.TestCase):
    def use(self, github):
        patch = mock.patch.object(ci_runs, "api", github)
        patch.start()
        self.addCleanup(patch.stop)
        return github

    def test_a_release_stops_the_runs_of_branches_that_wait_or_run(self):
        github = self.use(GitHub([
            run(1, "feature/a"),
            run(2, "fix/b", status="in_progress"),
            run(3, "docs/c", status="pending"),
            run(4, "feature/done", status="completed", conclusion="success"),
            # The release itself and the other runs on main
            run(5, "main"),
            run(6, "main", status="in_progress"),
            # A pull request from a fork
            run(7, "feature/a", repo="other/espnow2mqtt"),
            {**run(8, "feature/gone"), "head_repository": None},
        ]))  # fmt: skip
        self.assertEqual(sorted(ci_runs.pause(REPO, dry_run=False)), [1, 2, 3])
        self.assertEqual(sorted(github.posted), ["1/cancel", "2/cancel", "3/cancel"])

    def test_a_dry_run_changes_nothing(self):
        github = self.use(
            GitHub(
                [run(1, "feature/a", status="completed", conclusion="cancelled")],
                {"feature/a": "abc"},
            )
        )
        github.runs[2] = run(2, "fix/b")
        self.assertEqual(ci_runs.pause(REPO, dry_run=True), [2])
        self.assertEqual(ci_runs.resume(REPO, ["1"], dry_run=True), ["1"])
        self.assertEqual(github.posted, [])

    def test_it_starts_exactly_the_stopped_runs_again(self):
        github = self.use(GitHub(
            [
                run(1, "feature/a", "abc", "completed", "cancelled"),
                # Someone pushed to the branch, which has a run of its own
                run(2, "fix/b", "old", "completed", "cancelled"),
                # Someone started it again already
                run(3, "docs/c", "abc", "in_progress"),
                # It finished before the release could stop it
                run(4, "feature/d", "abc", "completed", "success"),
                # The branch is gone
                run(5, "feature/e", "abc", "completed", "cancelled"),
                # Nobody asked for this one
                run(6, "feature/f", "abc", "completed", "cancelled"),
            ],
            {"feature/a": "abc", "fix/b": "new", "docs/c": "abc", "feature/d": "abc", "feature/f": "abc"},
        ))  # fmt: skip
        started = ci_runs.resume(REPO, ["1", "2", "3", "4", "5", "404"], dry_run=False)
        self.assertEqual(started, ["1"])
        self.assertEqual(github.posted, ["1/rerun-failed-jobs"])

    def test_the_run_of_a_release_branch_stays_stopped(self):
        github = self.use(GitHub(
            [run(1, "release/v0.34.0", conclusion="cancelled"), run(2, "feature/a", conclusion="cancelled")],
            heads={"release/v0.34.0": "abc", "feature/a": "abc"},
        ))  # fmt: skip
        self.assertEqual(ci_runs.resume(REPO, ["1", "2"], dry_run=False), ["2"])
        self.assertEqual(github.posted, ["2/rerun-failed-jobs"])

    def test_a_run_that_never_got_a_job_starts_as_a_whole(self):
        stopped = [
            run(1, "feature/a", "abc", "completed", "cancelled"),
            run(2, "fix/b", "abc", "completed", "cancelled"),
        ]
        heads = {"feature/a": "abc", "fix/b": "abc"}
        github = self.use(
            GitHub(
                stopped, heads, refuses=("1/rerun-failed-jobs", "2/rerun-failed-jobs", "2/rerun")
            )
        )
        # GitHub refuses the second one both ways, and the tool goes on
        self.assertEqual(ci_runs.resume(REPO, ["2", "1"], dry_run=False), ["1"])
        self.assertEqual(
            github.posted, ["2/rerun-failed-jobs", "2/rerun", "1/rerun-failed-jobs", "1/rerun"]
        )


if __name__ == "__main__":
    unittest.main()
