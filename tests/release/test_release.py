#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Test the scripts for a release, without GitHub. Check docs/contributing/Release.md."""

import hashlib
import io
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))

from ci_files import ARTIFACTS  # noqa: E402
from firmware_archives import FIRMWARES  # noqa: E402

VERSION = "1.2.3"

CHANGELOG = """# Changelog

## [Unreleased]

## [1.2.3] - 2027-01-15

### Added

- **Something:** [here](docs/New.md#it), and [there](https://example.com/a) or [below](#below).

## [1.2.2] - 2026-12-01

- Something old
"""

# It only knows what publish_release.sh asks for. The files are the answers of GitHub.
GH = """#!/bin/sh
echo "$@" >> "$FAKE/calls"
PATCH=
while [ $# -gt 0 ]; do
    case "$1" in
        api | --paginate) ;;
        --method) PATCH=$2; shift ;;
        -F) [ "$2" = draft=false ] || exit 9; shift ;;
        --jq) JQ=$2; shift ;;
        *) FILE="$FAKE/$1" ;;
    esac
    shift
done
[ -f "$FILE.json" ] || { echo "gh: Not Found (HTTP 404)" >&2; exit 1; }
[ -z "$PATCH" ] || { jq '.draft = false' "$FILE.json" > "$FILE.new" && mv "$FILE.new" "$FILE.json"; }
exec jq -r "$JQ" "$FILE.json"
"""


class Test(unittest.TestCase):
    maxDiff = None

    def setUp(self):
        directory = tempfile.TemporaryDirectory(prefix="ocre release ")
        self.addCleanup(directory.cleanup)
        self.root = pathlib.Path(directory.name).resolve()
        self.source = self.root / "source"
        self.write(self.source / "src/common/version.h",
                   f'#define OCRE_VERSION_STRING "{VERSION}"\n')
        self.kconfig = self.source / "nuttx/ocre/Kconfig"
        self.write(self.kconfig, 'config SYSTEM_OCRE_VERSION\n\tstring "x"\n'
                   f'\tdefault "v{VERSION}"\n')
        shutil.copytree(ROOT / "scripts", self.source / "scripts",
                        ignore=shutil.ignore_patterns("sbom", "__pycache__"))
        self.environment = {**os.environ, "GIT_CONFIG_GLOBAL": "/dev/null",
                            "GITHUB_REPOSITORY": "somebody/ocre"}

    @staticmethod
    def write(path, data):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(data)

    def run_script(self, name, *arguments, message=None, fails=True, stderr=subprocess.STDOUT):
        """The output of a script of this repository, which has to have the message"""
        result = subprocess.run([self.source / "scripts" / name, *arguments], env=self.environment, text=True,
                                cwd=self.source, stdout=subprocess.PIPE, stderr=stderr)
        self.assertEqual(bool(message) and fails,
                         result.returncode != 0, result.stdout)
        self.assertIn(message or "", result.stdout)
        return result.stdout

    def git(self, *arguments):
        subprocess.run(["git", "-C", self.source, "-c", "user.name=Test", "-c", "user.email=test@example.com",
                        "-c", "commit.gpgsign=false", "-c", "tag.gpgsign=false", *arguments],
                       env=self.environment, check=True, stdout=subprocess.DEVNULL)


class CheckReleaseTest(Test):
    def setUp(self):
        super().setUp()
        self.changelog = self.source / "CHANGELOG.md"
        self.write(self.changelog, CHANGELOG)
        self.git("init", "-q")
        self.git("add", ".")
        self.git("commit", "-q", "-m", "First")
        # It is also its own remote repository
        self.git("remote", "add", "origin", self.source)

    def test_notes(self):
        notes = self.root / "notes.md"
        self.assertEqual(f"Ready to release {VERSION}\n", self.run_script(
            "check_release.sh", notes))
        text = notes.read_text()
        url = f"https://github.com/somebody/ocre/blob/v{VERSION}"
        self.assertTrue(text.startswith(
            "### Added\n\n- **Something:** "), text)
        self.assertIn(f"[here]({url}/docs/New.md#it)", text)
        self.assertIn(
            "[there](https://example.com/a) or [below](#below)", text)
        self.assertNotIn("Something old", text)
        self.assertIn(
            f"]({url}/docs/using/OciImage.md) `ghcr.io/somebody/ocre/ocre:{VERSION}`", text)

    def test_tag_exists(self):
        self.git("tag", f"v{VERSION}0")
        self.run_script("check_release.sh")
        self.git("tag", f"v{VERSION}")
        self.run_script("check_release.sh",
                        message=f"There is already a tag 'v{VERSION}'")

    def test_no_repository(self):
        self.git("remote", "set-url", "origin", self.root / "nothing")
        self.run_script("check_release.sh", message="Failed to get the tags")

    def test_version(self):
        for version in ("1.2", "1.2.3-rc1", "01.2.3", ""):
            with self.subTest(version):
                self.write(self.source / "src/common/version.h",
                           f'#define OCRE_VERSION_STRING "{version}"\n')
                self.run_script("check_release.sh",
                                message="is not MAJOR.MINOR.PATCH")

    def test_nuttx(self):
        for old in (f"v{VERSION}", "SYSTEM_OCRE_VERSION"):
            with self.subTest(old):
                text = self.kconfig.read_text()
                self.kconfig.write_text(text.replace(old, "main"))
                self.run_script("check_release.sh",
                                message="SYSTEM_OCRE_VERSION in nuttx/ocre/Kconfig is not")
                self.kconfig.write_text(text)

    def test_changelog(self):
        for old, new, message in (
                ("[1.2.3] - 2027-01-15", "[1.2.4] - 2027-01-15",
                 "has no section '## [1.2.3]"),
                ("[1.2.3] - 2027-01-15", "[1.2.3]", "has no section '## [1.2.3]"),
                ("[1.2.3] - 2027", "[1x2.3] - 2027",
                 "has no section '## [1.2.3]"),
                ("## [Unreleased]\n", "## [Unreleased]\n\n- More\n",
                 "still has changes in the section 'Unreleased'"),
                (CHANGELOG[CHANGELOG.index("### Added"):CHANGELOG.index("## [1.2.2]")], "",
                 "The section of 1.2.3 in CHANGELOG.md is empty"),
        ):
            with self.subTest(message=message, new=new):
                self.changelog.write_text(CHANGELOG.replace(old, new))
                self.run_script("check_release.sh", message=message)


@unittest.skipUnless(shutil.which("jq"), "This needs jq")
class PublishReleaseTest(Test):
    TAG = f"v{VERSION}"

    def setUp(self):
        super().setUp()
        self.write(self.root / "bin/gh", GH)
        (self.root / "bin/gh").chmod(0o755)
        self.github = self.root / "github"
        self.environment.update(
            PATH=f"{self.root}/bin:{os.environ['PATH']}", FAKE=str(self.github))
        self.answer(f"git/ref/tags/{self.TAG}",
                    {"object": {"type": "tag", "sha": "aaa"}})
        self.answer("git/tags/aaa", {"object": {"sha": "ccc"},
                                     "verification": {"verified": True, "reason": "valid"}})
        self.releases(self.release(1))

    def answer(self, path, data):
        self.write(self.github /
                   f"repos/somebody/ocre/{path}.json", json.dumps(data))

    def release(self, identifier, **values):
        return {"id": identifier, "draft": True, "tag_name": self.TAG, "target_commitish": "ccc",
                "html_url": f"https://example.com/{identifier}", **values}

    def releases(self, *releases):
        self.answer("releases", releases)
        for release in releases:
            self.answer(f"releases/{release['id']}", release)

    def publish(self, message, tag=TAG, fails=True, published=False):
        output = self.run_script(
            "publish_release.sh", "somebody/ocre", tag, message=message, fails=fails)
        calls = (self.github / "calls")
        self.assertEqual(
            published, calls.exists() and "PATCH" in calls.read_text(), output)

    def test_publish(self):
        self.releases(self.release(7, tag_name="v1.2.2", draft=False), self.release(8, tag_name="v1.2.30"),
                      self.release(1))
        self.publish("https://example.com/1", fails=False, published=True)

    def test_repeat(self):
        """For the OCI image, if the release is already public"""
        self.releases(self.release(1, draft=False))
        self.publish("already public", fails=False)

        # Somebody has moved the tag
        self.releases(self.release(
            1, draft=False, target_commitish="ddd"))
        self.publish("the release was made from ddd")

    def test_not_a_version(self):
        self.publish("'main' is not the tag of a version", tag="main")

    def test_no_tag(self):
        self.publish("Not Found", tag="v9.9.9")

    def test_tag_without_message(self):
        self.answer(f"git/ref/tags/{self.TAG}",
                    {"object": {"type": "commit", "sha": "ccc"}})
        self.publish("is not signed")

    def test_signature(self):
        for reason in ("unsigned", "unknown_key"):
            with self.subTest(reason):
                self.answer("git/tags/aaa", {"object": {"sha": "ccc"},
                                             "verification": {"verified": False, "reason": reason}})
                tag = self.TAG
                self.publish(
                    f"cannot verify the signature of the tag '{tag}': {reason}")

    def test_other_commit(self):
        self.releases(self.release(1, target_commitish="ddd"))
        self.publish(
            f"The tag '{self.TAG}' is on the commit ccc, but the release was made from ddd")

    def test_number_of_drafts(self):
        self.releases()
        self.publish("There is no draft")
        self.releases(self.release(1), self.release(2))
        self.publish("There is more than one release or draft")


# It gives the file "PATH.answer". A list can have several pages, "PATH.PAGE.answer".
GH_FILES = """#!/bin/sh
[ $# -eq 2 ] && [ "$1" = api ] || exit 9
echo "$2" >> "$FAKE/calls"
FILE="$FAKE/${2%%[?]*}"
PAGE="${2##*[?&]page=}"
[ ! -f "$FILE.$PAGE.answer" ] || FILE="$FILE.$PAGE"
[ -f "$FILE.answer" ] || { echo "gh: Not Found (HTTP 404)" >&2; exit 1; }
exec cat "$FILE.answer"
"""


class CiFilesTest(Test):
    """scripts/ci_files.py, which decides what is in a release"""

    COMMIT = "c" * 40

    def setUp(self):
        super().setUp()
        self.write(self.root / "bin/gh", GH_FILES)
        (self.root / "bin/gh").chmod(0o755)
        self.github = self.root / "github"
        self.summary = self.root / "summary.md"
        self.output = self.root / "ci"
        self.environment.update(PATH=f"{self.root}/bin:{os.environ['PATH']}", FAKE=str(self.github),
                                GITHUB_SHA=self.COMMIT, GITHUB_REF_NAME="main",
                                GITHUB_STEP_SUMMARY=str(self.summary))
        self.runs(self.run_of_ci(1))
        self.artifacts(1)

    def file(self, path):
        return self.github / f"repos/somebody/ocre/actions/{path}.answer"

    def answer(self, path, data):
        path = self.file(path)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data if isinstance(data, bytes)
                         else json.dumps(data).encode())

    def run_of_ci(self, identifier, **values):
        return {"id": identifier, "path": ".github/workflows/main.yml", "head_sha": self.COMMIT, "event": "push",
                "head_branch": "main", "repository": {"full_name": "somebody/ocre"},
                "head_repository": {"full_name": "somebody/ocre"}, "status": "completed", "conclusion": "success",
                "run_attempt": 1, "html_url": f"https://example.com/{identifier}", **values}

    def runs(self, *runs):
        self.answer("workflows/main.yml/runs",
                    {"total_count": len(runs), "workflow_runs": runs})
        for run in runs:
            self.answer(f"runs/{run['id']}", run)

    def artifact(self, identifier, name, sources=(None, None), text="", **values):
        """The archive has two SBOMs, and the text to know which one it is"""
        data = io.BytesIO()
        with zipfile.ZipFile(data, "w") as archive:
            archive.writestr("text", text)
            for index, source in enumerate(sources, 1):
                archive.writestr(f"{index}.spdx.json", json.dumps({"packages": [
                    {"name": "ocre"}, {"name": "ocre", "sourceInfo": source or f"Commit {self.COMMIT}"}]}))
        self.answer(f"artifacts/{identifier}/zip", data.getvalue())
        return {"id": identifier, "name": name, "expired": False, "created_at": "2027-01-15T19:10:00Z",
                "digest": f"sha256:{hashlib.sha256(data.getvalue()).hexdigest()}", **values}

    def artifacts(self, run, *others, changed=ARTIFACTS[0], **changes):
        """All the ones of a run. "changes" is for one of them."""
        artifacts = [self.artifact(100 * run + index, name, text=f"run {run}", **(changes if name == changed else {}))
                     for index, name in enumerate(ARTIFACTS)]
        artifacts += [*others,
                      {"id": 1, "name": "zephyr-workspace", "expired": True, "created_at": "2027-01-15T19:00:00Z"}]
        self.answer(f"runs/{run}/artifacts",
                    {"total_count": len(artifacts), "artifacts": artifacts})
        return artifacts

    def start(self, **arguments):
        shutil.rmtree(self.output, ignore_errors=True)
        self.summary.unlink(missing_ok=True)
        return self.run_script("ci_files.py", self.output, **arguments)

    def get(self, run=1, event="push"):
        # Everything in this output goes to $GITHUB_OUTPUT
        self.assertEqual(f"run={run}\nevent={event}\n",
                         self.start(stderr=subprocess.DEVNULL))
        self.assertFalse(self.summary.exists())
        for name in ARTIFACTS:
            self.assertEqual({"text", "1.spdx.json", "2.spdx.json"}, {
                path.name for path in (self.output / name).iterdir()})

    def refuse(self, message, *others):
        output = self.start(message=message)
        self.assertNotIn("run=", output)
        summary = self.summary.read_text()
        self.assertIn("There is no draft", summary)
        for text in others:
            self.assertIn(text, output)

    def text(self, name=ARTIFACTS[0]):
        return (self.output / name / "text").read_text()

    def test_names(self):
        """An artifact with another name would only be noticed when there is a release"""
        self.assertEqual(9, len(set(ARTIFACTS)))
        workflows = ROOT / ".github/workflows"
        for firmware in FIRMWARES:
            text = (workflows / f"{firmware.system}.yml").read_text()
            boards = [line.strip()[2:].replace("/", "_")
                      for line in text.splitlines() if line.strip().startswith("- ")]
            self.assertIn(firmware.board, boards)
            self.assertRegex(
                text, rf"name: ocre-{firmware.system}-\$.*-firmware\n")
        text = (workflows / "packages.yml").read_text()
        self.assertIn(
            "name: ocre-packages-${{ matrix.format }}-${{ matrix.architecture }}\n", text)
        formats, architectures = (re.search(rf"\n +{name}:\n((?: +- \w+\n)+)", text)[1].split()[1::2]
                                  for name in ("format", "architecture"))
        self.assertEqual({f"ocre-packages-{package}-{architecture}"
                          for package in formats for architecture in architectures},
                         {name for name in ARTIFACTS if name.startswith("ocre-packages-")})

    def test_get(self):
        self.get()
        self.assertEqual("run 1", self.text())
        self.assertIn(f"head_sha={self.COMMIT}&",
                      (self.github / "calls").read_text())

    def test_old_files(self):
        """They could be from another commit"""
        self.output.mkdir()
        self.run_script("ci_files.py", self.output, message="File exists")

    def test_no_run(self):
        self.runs()
        self.refuse("There is none.", "gh workflow run main.yml --ref main")

    def test_not_ours(self):
        """Each one of these alone is enough"""
        fork = {"full_name": "attacker/ocre"}
        for values in ({"head_sha": "d" * 40}, {"event": "pull_request"}, {"event": "schedule"},
                       {"head_repository": fork}, {"repository": fork},
                       {"head_repository": None}, {"head_branch": None},
                       {"head_branch": "other"},
                       {"path": ".github/workflows/other.yml"},
                       # The branch "main" of a fork can have the same commit
                       {"event": "pull_request", "head_repository": fork}):
            with self.subTest(values):
                self.runs(self.run_of_ci(1, **values))
                self.refuse("There is none.",
                            "Not for a release: https://example.com/1")
                # It also does not hide a good one
                self.runs(self.run_of_ci(9, **values), self.run_of_ci(1))
                self.get()

    def test_not_passed(self):
        for conclusion in ("failure", "cancelled", "timed_out", "skipped", "neutral"):
            with self.subTest(conclusion):
                self.runs(self.run_of_ci(1, conclusion=conclusion))
                self.refuse(
                    f"https://example.com/1 has not passed: {conclusion}.")

    def test_not_finished(self):
        # GitHub keeps no conclusion of the earlier attempt
        for status in ("queued", "in_progress"):
            self.runs(self.run_of_ci(1, status=status,
                      conclusion=None, run_attempt=2))
            self.refuse("https://example.com/1 has not finished. Wait for it.")

    def test_two_runs(self):
        by_hand = {"event": "workflow_dispatch"}
        self.artifacts(2)
        self.runs(self.run_of_ci(1), self.run_of_ci(2, **by_hand))
        self.get(2, "workflow_dispatch")
        self.assertEqual("run 2", self.text())

        # The other one is still good
        for values in ({"conclusion": "failure"}, {"status": "in_progress", "conclusion": None}):
            self.runs(self.run_of_ci(2, **by_hand, **values),
                      self.run_of_ci(1))
            self.get()
            self.assertEqual("run 1", self.text())

        self.runs(self.run_of_ci(1, conclusion="cancelled"),
                  self.run_of_ci(2, conclusion="failure"))
        self.refuse("https://example.com/1 has not passed",
                    "https://example.com/2 has not passed")

    def test_expired(self):
        self.artifacts(1, expired=True)
        self.refuse(
            f"has passed, but GitHub has already deleted {ARTIFACTS[0]}.", "gh workflow run main.yml --ref main")

        # Somebody has started another run for this
        self.artifacts(2)
        self.runs(self.run_of_ci(2), self.run_of_ci(1))
        self.get(2)

    def test_missing(self):
        for index, name in enumerate(ARTIFACTS):
            with self.subTest(name):
                artifacts = self.artifacts(1)
                del artifacts[index]
                self.answer("runs/1/artifacts",
                            {"total_count": len(artifacts), "artifacts": artifacts})
                self.refuse(f"https://example.com/1 does not have {name}.")

    def test_repeated_job(self):
        """GitHub keeps the files of both attempts. The order of the IDs says nothing about the time"""
        self.runs(self.run_of_ci(1, run_attempt=2))
        for identifier in (50, 150):
            with self.subTest(identifier):
                self.artifacts(1, self.artifact(identifier, ARTIFACTS[0], text="failed", expired=True,
                                                created_at="2027-01-15T19:04:05Z"))
                self.get()
                self.assertEqual("run 1", self.text())
                self.artifacts(1, self.artifact(identifier, ARTIFACTS[0], text="second",
                                                created_at="2027-01-15T19:11:15Z"))
                self.get()
                self.assertEqual("second", self.text())

    def test_pages(self):
        artifacts = self.artifacts(1)
        for page, part in enumerate((artifacts[:4], artifacts[4:]), 1):
            self.answer(f"runs/1/artifacts.{page}",
                        {"total_count": len(artifacts), "artifacts": part})
        self.get()

    def test_repeated_in_the_meantime(self):
        """After this script has looked at it"""
        for values in ({"run_attempt": 2, "conclusion": None}, {"run_attempt": 2}, {"conclusion": "failure"}):
            self.answer("runs/1", self.run_of_ci(1, **values))
            self.refuse("Somebody has started https://example.com/1 again")

    def test_other_content(self):
        for digest in ("sha256:0", None):
            self.artifacts(1, digest=digest)
            self.refuse(f"{ARTIFACTS[0]} has the checksum sha256:")

    def test_other_commit(self):
        for name in (ARTIFACTS[0], ARTIFACTS[-1]):
            for source in (f"Commit {'d' * 40}", f"Commit {self.COMMIT}, with changes"):
                for sources in ((source, None), (None, source)):
                    with self.subTest(name, sources=sources):
                        self.artifacts(1, changed=name, sources=sources)
                        self.refuse(f"and not from the commit {self.COMMIT}")
            self.artifacts(1, changed=name, sources=())
            self.refuse(f"There is no SBOM in {name}")

    def test_github_does_not_answer(self):
        for path in ("artifacts/104/zip", "workflows/main.yml/runs"):
            self.file(path).unlink()
            self.refuse("GitHub refused, or did not answer to",
                        "Not Found (HTTP 404)")

    def test_unexpected_answer(self):
        for answer, reason in (({"message": "x"}, "KeyError: 'workflow_runs'"), (b"<html>", "JSONDecodeError: "),
                               ({"total_count": 1, "workflow_runs": [self.run_of_ci(1, repository=None)]},
                                "TypeError: ")):
            with self.subTest(reason):
                self.answer("workflows/main.yml/runs", answer)
                self.refuse(
                    f"An answer of GitHub, or a file, is not as expected: {reason}")


@unittest.skipUnless(shutil.which("tar") and "GNU" in subprocess.run(
    ["tar", "--version"], capture_output=True, text=True).stdout, "This needs GNU tar")
class SourceArchiveTest(Test):
    def test_same_archive(self):
        """The commit decides what is in it, and not who creates it"""
        (self.source / "scripts/source_archive.sh").chmod(0o755)
        self.git("init", "-q")
        self.git("add", ".")
        self.git("commit", "-q", "-m", "First")
        archives = []
        for umask in (0o022, 0o077, 0o002):
            directory = self.root / f"umask-{umask}"
            before = os.umask(umask)
            try:
                self.run_script("source_archive.sh", directory)
            finally:
                os.umask(before)
            archives.append(
                (directory / f"ocre-runtime-{VERSION}.tar.gz").read_bytes())
        self.assertTrue(archives[0])
        self.assertEqual(1, len(set(archives)))


# It only knows the question for an image, and gives the answer of the registry
DOCKER = """#!/bin/sh
echo "$@" >> "$FAKE/calls"
[ -f "$FAKE/answer" ] || exit 0
cat "$FAKE/answer" >&2
exit 1
"""


class DevcontainerTagTest(Test):
    """scripts/devcontainer_tag.sh, for the images of CI"""

    def setUp(self):
        super().setUp()
        self.write(self.root / "bin/docker", DOCKER)
        (self.root / "bin/docker").chmod(0o755)
        self.registry = self.root / "registry"
        self.registry.mkdir()
        self.environment.update(PATH=f"{self.root}/bin:{os.environ['PATH']}", FAKE=str(self.registry),
                                GITHUB_REF="refs/heads/main", GITHUB_SHA="abc", GITHUB_EVENT_NAME="push",
                                GITHUB_RUN_ID="42", GITHUB_RUN_ATTEMPT="1")
        self.write(self.source / "Dockerfile", "FROM something")
        self.write(self.source / "west.yml", "version: 1")
        self.git("init", "-q")
        self.commit()

    def commit(self):
        self.git("add", ".")
        self.git("commit", "-q", "--allow-empty", "-m", "Something")

    def tag(self, **environment):
        before = self.environment
        self.environment = {**before, **environment}
        try:
            output = self.run_script(
                "devcontainer_tag.sh", "registry/image", "Dockerfile", "west.yml")
        finally:
            self.environment = before
        return dict(line.split("=", 1) for line in output.splitlines())

    def test_only_the_files_count(self):
        first = self.tag()
        self.assertRegex(first["tag"], "^files-[0-9a-f]+$")
        self.assertEqual("false", first["build"])
        self.assertIn(
            f"registry/image:{first['tag']}", (self.registry / "calls").read_text())
        self.write(self.source / "other", "x")
        self.commit()
        self.assertEqual(first, self.tag(
            GITHUB_SHA="def", GITHUB_REF="refs/heads/other"))
        for name in ("Dockerfile", "west.yml"):
            self.write(self.source / name, f"changed {name}")
            self.commit()
            other = self.tag()
            self.assertNotEqual(first["tag"], other["tag"])
            first = other

    def test_not_in_the_registry(self):
        """Also after a run that was cancelled: the next one builds it"""
        files = self.tag()["tag"]
        (self.registry / "answer").write_text("manifest unknown\n")
        for answer in ("manifest unknown", "no such manifest: registry/image", "name unknown: not there",
                       "denied: denied"):
            (self.registry / "answer").write_text(f"{answer}\n")
            self.assertEqual({"tag": files, "files": files,
                             "build": "true"}, self.tag())

        # Another branch must never change what main uses
        self.assertEqual({"tag": "def", "files": files, "build": "true"},
                         self.tag(GITHUB_REF="refs/heads/other", GITHUB_SHA="def"))

    def test_by_hand(self):
        """It builds the image again, although there is one. The others use it only after the tests."""
        files = self.tag()["tag"]
        for ref in ("main", "other"):
            self.assertEqual({"tag": "run-42", "files": files, "build": "true"}, self.tag(
                GITHUB_REF=f"refs/heads/{ref}", GITHUB_EVENT_NAME="workflow_dispatch"))

    def test_registry_does_not_answer(self):
        for answer in ("connection refused", "permission denied while trying to connect to the Docker daemon socket",
                       "docker-credential-desktop: executable file not found in $PATH"):
            (self.registry / "answer").write_text(f"{answer}\n")
            self.run_script("devcontainer_tag.sh", "registry/image",
                            "Dockerfile", "west.yml", message=answer)

    def publish(self, *tags, **environment):
        (self.registry / "calls").write_text("")
        self.write(self.root / "bin/gh", "#!/bin/sh\necho newest\n")
        (self.root / "bin/gh").chmod(0o755)
        before = self.environment
        self.environment = {
            **before, "GITHUB_REPOSITORY": "o/r", **environment}
        try:
            self.run_script("devcontainer_publish.sh", "registry/image", *tags)
        finally:
            self.environment = before
        return (self.registry / "calls").read_text()

    def test_publish(self):
        latest = "buildx imagetools create -t registry/image:latest"
        self.assertEqual(f"{latest} registry/image:files-1\n",
                         self.publish("files-1", "files-1"))
        self.assertEqual(f"{latest} -t registry/image:files-1 registry/image:run-42\n",
                         self.publish("run-42", "files-1"))
        # An old run that somebody starts again
        self.assertEqual("", self.publish(
            "run-42", "files-1", GITHUB_RUN_ATTEMPT="2"))
        self.assertIn(latest, self.publish("run-42", "files-1",
                      GITHUB_RUN_ATTEMPT="2", GITHUB_SHA="newest"))

    def test_missing_file(self):
        self.run_script("devcontainer_tag.sh", "registry/image",
                        "nothing", message="nothing")


class StaticAnalysisTest(unittest.TestCase):
    """scripts/cppcheck_filter.awk, which alone decides if a message of cppcheck is an error"""

    def filter(self, *lines):
        return subprocess.run(["awk", "-f", ROOT / "scripts/cppcheck_filter.awk"], check=True, text=True,
                              input="".join(f"{line}\n" for line in lines), stdout=subprocess.PIPE).stdout

    def test_ours(self):
        for check in ("nullPointer", "invalidPrintfArgType_sint", "va_end_missing", "iterators1", "new-check"):
            message = (f"cppcheck: /w/src/a.c:3:1: warning: Something [{check}]", "int a[] = {0}; // [x]", "    ^",
                       "  /w/wasm-micro-runtime/a.h:1:1: note: here", "x", "^")
            theirs = (f"cppcheck: /w/wasm-micro-runtime/b.c:3:1: error: Other [{check}]", "code;", "^",
                      "  /w/src/a.c:1:1: note: here")
            with self.subTest(check):
                shown = "".join(f"{line}\n" for line in message)
                self.assertEqual(shown, self.filter(*message))
                self.assertEqual("", self.filter(*theirs))
                self.assertEqual(shown, self.filter(
                    *theirs, *message, *theirs))

    def test_stopped(self):
        self.assertIn("has not checked the complete file", self.filter(
            "cppcheck: /w/wasm-micro-runtime/b.h:3:2: error: #error x [preprocessorErrorDirective]"))

    def test_unknown(self):
        for line in ("cppcheck: error: unrecognized command line option", "Segmentation fault"):
            self.assertEqual(f"{line}\n", self.filter(line))


class FilesTest(Test):
    def setUp(self):
        super().setUp()
        self.artifacts = self.root / "artifacts"
        self.files = self.root / "files"
        for firmware in FIRMWARES:
            directory = self.directory(firmware)
            for name in (*firmware.files, "LICENSES.txt", "zephyr/zephyr.elf"):
                self.write(directory / name, f"{name} for {firmware.board}")
            self.write_sbom(firmware)

    def directory(self, firmware):
        return self.artifacts / f"ocre-{firmware.system}-{firmware.board}-firmware"

    def write_sbom(self, firmware, version=VERSION):
        path = self.directory(firmware) / firmware.files[0]
        checksum = hashlib.sha256(path.read_bytes()).hexdigest()
        self.write(self.directory(firmware) / "sbom.spdx.json", json.dumps({
            "creationInfo": {"created": "2027-01-15T10:20:30Z"},
            "packages": [{"versionInfo": version, "packageFileName": path.name,
                          "checksums": [{"algorithm": "SHA256", "checksumValue": checksum}]}]}))

    def create(self, message=None):
        self.run_script("firmware_archives.py", self.artifacts,
                        self.files, message=message)

    def test_firmware(self):
        self.create()
        for firmware in FIRMWARES:
            name = f"ocre-firmware-{VERSION}-{firmware.system}-{firmware.board}"
            with self.subTest(name), zipfile.ZipFile(self.files / f"{name}.zip") as archive:
                files = [pathlib.Path(file).name for file in firmware.files]
                self.assertEqual({f"{name}/{file}" for file in (*files, "README.txt", "LICENSES.txt", "sbom.spdx.json")},
                                 set(archive.namelist()))
                readme = archive.read(f"{name}/README.txt").decode()
                for file in files:
                    self.assertIn(file, readme)
                    self.assertEqual((self.directory(firmware) / firmware.files[files.index(file)]).read_bytes(),
                                     archive.read(f"{name}/{file}"))
                self.assertNotRegex(readme, "[{}]")
                self.assertLessEqual(max(map(len, readme.splitlines())), 110)
                # What it refers to exists
                pages = [text.split()[0]
                         for text in readme.split(f"/blob/v{VERSION}/")[1:]]
                # The board, and only with a network: the SSH server, the remote control and the certificates
                board = f"docs/building/boards/{firmware.page}"
                if firmware.network:
                    self.assertEqual([board, f"docs/using/RemoteShell.md#{firmware.system}",
                                      "docs/using/RemoteControl.md#nuttx-and-zephyr",
                                      "src/samples/firmware/certificates.conf"], pages)
                else:
                    self.assertEqual([f"{board}#build"], pages)
                    self.assertIn("cannot run containers", readme)
                    self.assertNotIn("ocre load", readme)
                for page in pages:
                    path, _, section = page.partition("#")
                    self.assertTrue((ROOT / path).is_file(), page)
                    if section:
                        titles = re.findall(
                            r"^##+ (.+)$", (ROOT / path).read_text(encoding="utf-8"), re.MULTILINE)
                        self.assertIn(section, [title.lower().replace(
                            " ", "-") for title in titles])

        # The same files give the same archives
        before = {path: path.read_bytes() for path in self.files.iterdir()}
        self.create()
        self.assertEqual(before, {path: path.read_bytes()
                         for path in self.files.iterdir()})

    def test_firmware_is_wrong(self):
        firmware = FIRMWARES[-1]
        directory = self.directory(firmware)
        for name in (firmware.files[0], "LICENSES.txt", "sbom.spdx.json"):
            with self.subTest(name):
                data = (directory / name).read_text()
                (directory / name).write_text("")
                self.create("is missing or empty")
                (directory / name).unlink()
                self.create("is missing or empty")
                (directory / name).write_text(data)
        self.write_sbom(firmware, "1.2.2")
        self.create("has the version 1.2.2, and not 1.2.3")
        self.write_sbom(firmware)
        (directory / firmware.files[0]).write_text("from another build")
        self.create(f"is not for {firmware.files[0]}")

    def test_all_the_files(self):
        self.create()
        packages = [f"ocre-{package}_{VERSION}-1_{architecture}.deb" for package in ("client", "server", "daemonless")
                    for architecture in ("amd64", "arm64")]
        packages += [f"ocre-{package}-{VERSION}-1.fc44.{architecture}.rpm" for package in ("client", "server", "daemonless")
                     for architecture in ("x86_64", "aarch64")]
        keys = (f"ocre-keys_{VERSION}-1_all.deb",
                f"ocre-keys-{VERSION}-1.fc44.noarch.rpm")
        for name in (f"ocre-runtime-{VERSION}.tar.gz", *keys, *packages, *(f"{name}.spdx.json" for name in packages)):
            self.write(self.files / name, "x")
        self.run_script("check_release_files.sh", self.files,
                        message="All the 32 files are there", fails=False)

        for path in sorted(self.files.iterdir()):
            with self.subTest(path.name):
                data = path.read_bytes()
                path.unlink()
                self.run_script("check_release_files.sh",
                                self.files, message="ERROR: missing, empty")
                path.write_bytes(b"")
                self.run_script("check_release_files.sh",
                                self.files, message="ERROR: missing, empty")
                path.write_bytes(data)

        self.write(self.files / "other", "x")
        self.run_script("check_release_files.sh", self.files,
                        message="there are 33 files, and not 32")


if __name__ == "__main__":
    unittest.main()
