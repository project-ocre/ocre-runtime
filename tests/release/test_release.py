#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Test the scripts for a release, without GitHub. Check docs/contributing/Release.md."""

import hashlib
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))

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

    def run_script(self, name, *arguments, message=None, fails=True):
        """The output of a script of this repository, which has to have the message"""
        result = subprocess.run([self.source / "scripts" / name, *arguments], env=self.environment, text=True,
                                cwd=self.source, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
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
                # The board, and only with a network: the SSH server and the certificates
                board = f"docs/building/boards/{firmware.page}"
                if firmware.network:
                    self.assertEqual([board, f"docs/using/RemoteShell.md#{firmware.system}",
                                      "src/samples/firmware/certificates.conf"], pages)
                else:
                    self.assertEqual([f"{board}#build"], pages)
                    self.assertIn("cannot run containers", readme)
                    self.assertNotIn("ocre load", readme)
                for page in pages:
                    path, _, section = page.partition("#")
                    self.assertTrue((ROOT / path).is_file(), page)
                    if section:
                        self.assertIn(f"\n## {section}\n", (ROOT / path).read_text(
                            encoding="utf-8").lower())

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
        for name in (f"ocre-runtime-{VERSION}.tar.gz", *packages, *(f"{name}.spdx.json" for name in packages)):
            self.write(self.files / name, "x")
        self.run_script("check_release_files.sh", self.files,
                        message="All the 30 files are there", fails=False)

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
                        message="there are 31 files, and not 30")


if __name__ == "__main__":
    unittest.main()
