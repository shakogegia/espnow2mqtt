#!/usr/bin/env python3
"""Stops the CI runs of branches while a release builds, and starts them again after it.

  tools/ci_runs.py pause            cancels the runs of CI that wait or run on a branch
                                    of this repository, and prints their ids
  tools/ci_runs.py resume <id>...   starts each of them again, unless something else
                                    happened to it or to its branch since

With --dry-run in front of the command, it only says what it would do. It needs gh, a
token in GH_TOKEN that may write actions, and the repository in GITHUB_REPOSITORY.
ci.yml pauses for the commit of a new version, so that the release gets the runners,
and release.yml resumes when the release is out or has failed.
"""

import json
import os
import subprocess
import sys
from urllib.parse import quote

# In these, GitHub has not finished a run
ACTIVE = ("queued", "in_progress", "pending", "waiting", "requested")
# The branch of a release stays where it was after its merge, and the release checks the same
MERGED = "release/"


def api(path: str, post: bool = False) -> dict | None:
    """Call GitHub's API, and return None if GitHub refuses."""
    command = ["gh", "api", *(["-X", "POST"] if post else []), path]
    result = subprocess.run(command, capture_output=True, text=True, check=False)
    if result.returncode:
        print(f"{path}: {result.stderr.strip()}", file=sys.stderr)
        return None
    return json.loads(result.stdout) if result.stdout.strip() else {}


def active_runs(repo: str) -> list[dict]:
    """Return the runs of CI for a push to a branch of this repository, but not to main."""
    found = {}
    for status in ACTIVE:
        runs = api(
            f"repos/{repo}/actions/workflows/ci.yml/runs?status={status}&event=push&per_page=100"
        )
        for run in (runs or {}).get("workflow_runs", []):
            ours = (run.get("head_repository") or {}).get("full_name") == repo
            if ours and run["head_branch"] != "main":
                found[run["id"]] = run
    return list(found.values())


def pause(repo: str, dry_run: bool) -> list[int]:
    paused = []
    for run in active_runs(repo):
        print(f"Stops run {run['id']} of {run['head_branch']}", file=sys.stderr)
        if not dry_run:
            api(f"repos/{repo}/actions/runs/{run['id']}/cancel", post=True)
        paused.append(run["id"])
    return paused


def resume(repo: str, ids: list[str], dry_run: bool) -> list[str]:
    started = []
    for run_id in ids:
        run = api(f"repos/{repo}/actions/runs/{run_id}")
        if not run:
            continue
        branch = run["head_branch"]
        if run.get("conclusion") != "cancelled":
            print(
                f"Leaves run {run_id} of {branch}: it runs again or has finished", file=sys.stderr
            )
            continue
        if branch.startswith(MERGED):
            print(
                f"Leaves run {run_id} of {branch}: the release has what this branch has",
                file=sys.stderr,
            )
            continue
        head = (
            (api(f"repos/{repo}/git/ref/heads/{quote(branch)}") or {}).get("object", {}).get("sha")
        )
        if head != run["head_sha"]:
            print(
                f"Leaves run {run_id} of {branch}: the branch has a newer commit or is gone",
                file=sys.stderr,
            )
            continue
        print(f"Starts run {run_id} of {branch} again", file=sys.stderr)
        if not dry_run:
            # Only the jobs that didn't finish. GitHub may refuse that for a run that never
            # got a job, and then the whole run starts again.
            again = f"repos/{repo}/actions/runs/{run_id}"
            if (
                api(f"{again}/rerun-failed-jobs", post=True) is None
                and api(f"{again}/rerun", post=True) is None
            ):
                continue
        started.append(run_id)
    return started


def main() -> None:
    args = sys.argv[1:]
    dry_run = args[:1] == ["--dry-run"]
    repo = os.environ.get("GITHUB_REPOSITORY")
    match args[dry_run:]:
        case ["pause"] if repo:
            print(" ".join(str(run) for run in pause(repo, dry_run)))
        case ["resume", *ids] if repo and all(run.isdigit() for run in ids):
            resume(repo, ids, dry_run)
        case _:
            sys.exit(__doc__)


if __name__ == "__main__":
    main()
