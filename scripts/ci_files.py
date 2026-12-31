#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Get the files for a release from the run of CI that has tested its commit.

It looks for a run of main.yml that has passed for exactly this commit, and
downloads the packages and the firmware of this run. Each artifact gets its own
directory with its name. Check docs/contributing/Release.md.

It needs GITHUB_REPOSITORY, GITHUB_SHA and GITHUB_REF_NAME, and the GitHub CLI
with permission to read the runs. It writes these lines, for $GITHUB_OUTPUT:

  run=ID        the run
  event=EVENT   what has started it
"""

import argparse
import hashlib
import io
import json
import os
import pathlib
import subprocess
import sys
import zipfile

from firmware_archives import FIRMWARES

WORKFLOW = "main.yml"

# Only who can write to the repository can start these. A pull request has other files than its commit, because GitHub
# merges it with the main branch first. And it can come from anybody.
EVENTS = ("push", "workflow_dispatch")

ARTIFACTS = (*(f"ocre-packages-{package}-{architecture}" for package in ("deb", "rpm")
               for architecture in ("amd64", "arm64")),
             *(f"ocre-{firmware.system}-{firmware.board}-firmware" for firmware in FIRMWARES))


class CiError(Exception):
    pass


def github(path):
    """The answer of GitHub, in bytes"""
    result = subprocess.run(["gh", "api", path], capture_output=True)
    if result.returncode:
        reason = result.stderr.decode(errors="replace").strip()
        raise CiError(
            f"GitHub refused, or did not answer to {path}: {reason}")
    return result.stdout


def get_list(path, name):
    """All the pages of a list"""
    entries = []
    separator = "&" if "?" in path else "?"
    for page in range(1, 100):
        answer = json.loads(
            github(f"{path}{separator}per_page=100&page={page}"))
        entries += answer[name]
        if not answer[name] or len(entries) >= answer["total_count"]:
            break
    return entries


def is_ours(run, repository, branch, commit):
    """If it has tested this commit, and nobody else could have changed what it has built. GitHub already looks for the
    workflow and the commit, but everything depends on this."""
    # It is null if somebody has deleted the fork
    head = run["head_repository"] or {}
    return (run["path"] == f".github/workflows/{WORKFLOW}" and run["head_sha"] == commit
            and run["event"] in EVENTS and run["head_branch"] == branch
            and run["repository"]["full_name"] == repository and head.get("full_name") == repository)


def find_artifacts(run, repository):
    """The artifacts for a release, or what is wrong with this run"""
    if run["status"] != "completed":
        raise CiError("has not finished. Wait for it")
    if run["conclusion"] != "success":
        raise CiError(f"has not passed: {run['conclusion']}. If the reason has nothing to do with the commit, use "
                      '"Re-run failed jobs" there')
    newest = {}
    for artifact in get_list(f"repos/{repository}/actions/runs/{run['id']}/artifacts", "artifacts"):
        # A job that was repeated has uploaded its files again, and the old ones are still there. Its last attempt is the
        # one that has passed. Only the time tells which one this is: a newer artifact can have a lower ID.
        name = artifact["name"]
        if name not in newest or artifact["created_at"] > newest[name]["created_at"]:
            newest[name] = artifact
    missing = [name for name in ARTIFACTS if name not in newest]
    if missing:
        raise CiError(f"does not have {', '.join(missing)}")
    expired = [name for name in ARTIFACTS if newest[name]["expired"]]
    if expired:
        raise CiError(
            f"has passed, but GitHub has already deleted {', '.join(expired)}")
    return [newest[name] for name in ARTIFACTS]


def find_run(repository, branch, commit):
    """The newest run with everything that a release needs, and its artifacts"""
    runs = get_list(
        f"repos/{repository}/actions/workflows/{WORKFLOW}/runs?head_sha={commit}", "workflow_runs")
    problems = []
    for run in sorted(runs, key=lambda run: run["id"], reverse=True):
        if not is_ours(run, repository, branch, commit):
            print(f"Not for a release: {run['html_url']} ({run['event']}, {run['head_branch']})",
                  file=sys.stderr)
            continue
        try:
            return run, find_artifacts(run, repository)
        except CiError as error:
            problems.append(f"{run['html_url']} {error}.")
    if not problems:
        problems.append("There is none.")
    where = f"the commit {commit} of {branch}"
    raise CiError("\n".join((
        f"No run of CI can be used for {where}:", "", *problems, "",
        "A release only has files that CI has built and tested. Start this workflow again after a run has passed.",
        f"To start a new run: gh workflow run {WORKFLOW} --ref {branch}")))


def check_commit(directory, commit):
    """The SBOMs have the commit of the source code. It says "with changes" if it was not exactly this one."""
    sboms = sorted(directory.glob("*.spdx.json"))
    if not sboms:
        raise CiError(f"There is no SBOM in {directory.name}")
    for sbom in sboms:
        packages = json.loads(sbom.read_text(encoding="utf-8"))["packages"]
        # A program can also have this name, but not this text
        sources = [package["sourceInfo"] for package in packages
                   if package["name"] == "ocre" and "sourceInfo" in package]
        if sources != [f"Commit {commit}"]:
            raise CiError(
                f"{directory.name}/{sbom.name} is from {sources}, and not from the commit {commit}")


def download(artifact, repository, output, commit):
    data = github(
        f"repos/{repository}/actions/artifacts/{artifact['id']}/zip")
    digest = f"sha256:{hashlib.sha256(data).hexdigest()}"
    if digest != artifact.get("digest"):
        raise CiError(
            f"{artifact['name']} has the checksum {digest}, and not {artifact.get('digest')}")
    directory = output / artifact["name"]
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        archive.extractall(directory)
    check_commit(directory, commit)
    print(f"{artifact['name']}: {digest}", file=sys.stderr)


def get_files(repository, branch, commit, output):
    run, artifacts = find_run(repository, branch, commit)
    print(f"Using {run['html_url']}", file=sys.stderr)
    # There must be nothing else in it
    output.mkdir(parents=True)
    for artifact in artifacts:
        download(artifact, repository, output, commit)
    # Somebody could have started it again in the meantime. Then the files can be from a job that has not passed.
    now = json.loads(github(f"repos/{repository}/actions/runs/{run['id']}"))
    if (now["run_attempt"], now["conclusion"]) != (run["run_attempt"], "success"):
        raise CiError(
            f"Somebody has started {run['html_url']} again. Wait for it, and start this workflow again")
    return run


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("output", type=pathlib.Path,
                        help="a new directory")
    args = parser.parse_args()

    names = ("GITHUB_REPOSITORY", "GITHUB_REF_NAME", "GITHUB_SHA")
    if not all(os.environ.get(name) for name in names):
        sys.exit(f"{parser.prog}: this needs {', '.join(names)}")
    try:
        try:
            run = get_files(*(os.environ[name] for name in names), args.output)
        except (LookupError, TypeError, ValueError) as error:
            raise CiError("An answer of GitHub, or a file, is not as expected: "
                          f"{type(error).__name__}: {error}") from error
    except (CiError, OSError, zipfile.BadZipFile) as error:
        # Also in the page of the run, where people look first
        if "GITHUB_STEP_SUMMARY" in os.environ:
            with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as summary:
                paragraphs = str(error).replace("\n", "\n\n")
                print(f"**There is no draft.**\n\n{paragraphs}", file=summary)
        sys.exit(f"{parser.prog}: {error}")
    print(f"run={run['id']}\nevent={run['event']}")


if __name__ == "__main__":
    main()
