#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Exchange images between Ocre and the other tools for OCI images: Podman, Docker, containerd, skopeo, oras, wkg and
cosign.

It installs the package of Ocre in the container with these tools, which is a part of the Ocre SDK. The SDK has the
same test for ocre-image. Check docs/contributing/tests/PackageTests.md.
"""

import argparse
import json
import pathlib
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
SDK_TOOLS = ROOT / "ocre-sdk/tools"

box = None
ours = None
options = None


def setUpModule():
    global box, ours
    box = oci_tools.Tools(options.downloads, name="ocre-compatibility",
                          options=("-v", f"{options.packages}:/packages:ro"))
    # Also if something fails here
    if not options.keep:
        unittest.addModuleCleanup(box.remove)
    box.install("/packages/ocre-daemonless-[0-9]*.$(uname -m).rpm")
    docker("cp", options.sdk_tools / "ocre-image",
           f"{box.name}:/usr/local/bin/ocre-image")
    # One image with a signature, as a file and in the registry
    ours = build(f"{REGISTRY}/test/ours:1", "ours.tar", "--sign-key key.pem")


def build(name, file, more="", arguments=None):
    """Make an image, and send it to the registry. Returns the digest."""
    return box.run(f"ocre-image build -t {name} -o {file} {more} args.wasm "
                   f"{oci_tools.ARGUMENTS if arguments is None else arguments} && "
                   f"ocre-image push {file}").splitlines()[-2].strip()


class CompatibilityTest(unittest.TestCase):
    maxDiff = None

    #: The command, with its options
    ocre = "ocre"

    def setUp(self):
        # Each test has other names, so no program can have the image already
        self.name = f"{REGISTRY}/test/{self._testMethodName}:1"
        self.file = f"{self._testMethodName}.tar"
        self.addCleanup(box.run, "rm -rf /etc/ocre/trust; ocre image prune -a")

    def get_digest(self, name):
        lines = box.run(f"ocre image inspect {name}").splitlines()
        return dict(line.split(": ", 1) for line in lines)["digest"]

    def check_ocre(self, name, arguments=""):
        self.assertIn(oci_tools.OUTPUT, box.run(
            f"{self.ocre} run --rm {name} {arguments}"))

    def check_podman(self, name):
        self.assertIn(oci_tools.OUTPUT, box.run(
            f"{oci_tools.PODMAN_RUN} --pull never {name}"))


class Images(CompatibilityTest):
    """The images of the others in Ocre"""

    def test_podman(self):
        box.run(
            f"podman build --platform wasip1/wasm -t {self.name} . && podman push {self.name}")
        self.check_ocre(self.name)

    def test_podman_file(self):
        for more in ("", "--uncompressed"):
            with self.subTest(more):
                box.run(f"podman build --platform wasip1/wasm -t {self.name} . && rm -f {self.file} && "
                        f"podman save {more} --format oci-archive -o {self.file} {self.name} && ocre load {self.file}")
                self.check_ocre(f"--pull never {self.name}")

    def test_docker_file(self):
        with tempfile.TemporaryDirectory() as directory:
            for file in ("args.wasm", "Containerfile", "web"):
                docker("cp", f"{box.name}:/work/{file}", directory)
            docker("build", "-q", "--platform", "wasip1/wasm", "-t", self.name, "-f", f"{directory}/Containerfile",
                   directory)
            self.addCleanup(docker, "rmi", self.name)
            docker("save", "-o", f"{directory}/{self.file}", self.name)
            docker("cp", f"{directory}/{self.file}", f"{box.name}:/work/")
        box.run(f"ocre load {self.file}")
        self.check_ocre(f"--pull never {self.name}")

    def test_containerd_file(self):
        box.run(f"ctr images import --local --all-platforms --no-unpack ours.tar && "
                f"ctr images export --local --all-platforms {self.file} {REGISTRY}/test/ours:1 && ocre load {self.file}")
        self.assertEqual(ours, self.get_digest(f"{REGISTRY}/test/ours:1"))

    def test_skopeo_file(self):
        box.run(f"rm -f {self.file}; skopeo copy --preserve-digests docker://{REGISTRY}/test/ours:1 "
                f"oci-archive:{self.file}:{self.name} && ocre load {self.file}")
        self.assertEqual(ours, self.get_digest(self.name))

    def test_wkg(self):
        """It says that every program is for wasip2. The format has no place for arguments."""
        box.run(f"wkg oci push --insecure {REGISTRY} {self.name} args.wasm")
        self.check_ocre(self.name, oci_tools.ARGUMENTS)

    def test_oras_artifact(self):
        box.run("oras push --plain-http --artifact-type application/vnd.wasm.config.v0+json "
                f"{self.name} args.wasm:application/wasm")
        self.check_ocre(self.name, oci_tools.ARGUMENTS)

    def test_registry_of_docker(self):
        name = f"{oci_tools.OLD_REGISTRY}/test/image:1"
        build(name, self.file)
        self.check_ocre(name)

    def test_logins(self):
        """What Podman, and Docker and oras, have saved"""
        name = f"{oci_tools.PRIVATE_REGISTRY}/test/image:1"
        password = f"echo '{oci_tools.PASSWORD}' |"
        login = f"-u {oci_tools.USER} --password-stdin {oci_tools.PRIVATE_REGISTRY}"
        box.run(f"ocre-image build -t {name} -o {self.file} args.wasm {oci_tools.ARGUMENTS} && "
                f"{password} ocre-image push -u {oci_tools.USER} --password-stdin {self.file} {name}")
        box.fails(f"ocre pull {name}")
        for command in ("podman login --authfile /work/run/containers/auth.json", "oras login --plain-http"):
            with self.subTest(command):
                box.run(f"rm -rf /root/.docker run; mkdir -p run/containers; {password} {command} {login} && "
                        f"XDG_RUNTIME_DIR=/work/run ocre pull {name}")
                box.run("ocre image prune -a")


class Signatures(CompatibilityTest):
    ocre = "ocre --only-signed-images"

    def setUp(self):
        super().setUp()
        box.run("mkdir -p /etc/ocre/trust && cp key.pub /etc/ocre/trust/key.pem")

    def test_cosign(self):
        """With both kinds of registries"""
        for registry in (REGISTRY, oci_tools.OLD_REGISTRY):
            with self.subTest(registry):
                name = f"{registry}/test/cosign:1"
                build(name, self.file)
                self.assertIn("is not signed", box.fails(
                    f"{self.ocre} pull {name}"))
                box.run(f"{oci_tools.COSIGN_SIGN} {name}")
                self.check_ocre(name)
                # The next one has the same digest, and this signature is stored too
                box.run("ocre image prune -a")

    def test_ocre_image(self):
        """Each type of key, and two keys if only the second one is trusted. The registry keeps all the signatures of an
        image, so each one has another name."""
        for number, (keys, trusted, other) in enumerate((
                (("",), "", "-521"), (("-521",), "-521", ""), (("", "-521"), "-521", None))):
            with self.subTest(keys=keys):
                name = f"{REGISTRY}/test/ocre-image-{number}:1"
                more = " ".join(f"--sign-key key{key}.pem" for key in keys)
                build(name, self.file, more)
                if other is not None:
                    box.run(f"cp key{other}.pub /etc/ocre/trust/key.pem")
                    box.fails(f"{self.ocre} pull {name}")
                box.run(f"cp key{trusted}.pub /etc/ocre/trust/key.pem")
                self.check_ocre(name)
                box.run("ocre image prune -a")

    def test_oras(self):
        """A copy with everything that belongs to the image, in a registry and in a file"""
        box.run(
            f"oras copy -r --from-plain-http --to-plain-http {REGISTRY}/test/ours:1 {self.name}")
        self.assertEqual(ours, box.run(
            f"{self.ocre} pull {self.name}").splitlines()[-1])
        box.run(f"rm -rf layout; oras copy -r --from-plain-http --to-oci-layout {REGISTRY}/test/ours:1 layout:1 && "
                f"tar cf {self.file} -C layout . && ocre image prune -a && {self.ocre} load -t oras:1 {self.file}")
        self.assertEqual(ours, self.get_digest("oras:1"))

    def test_saved(self):
        """cosign accepts the image after 'ocre save'"""
        box.run(f"{self.ocre} pull {REGISTRY}/test/ours:1 && ocre save -o {self.file} {REGISTRY}/test/ours:1 && "
                f"ocre-image push {self.file} {self.name} && {oci_tools.COSIGN_VERIFY} {self.name}")


class SavedImages(CompatibilityTest):
    """What 'ocre save' writes, in the others"""

    def save(self, more=""):
        digest = build(self.name, "first.tar", more)
        box.run(
            f"ocre pull {self.name} && ocre save -o {self.file} {self.name}")
        return digest

    def test_podman(self):
        self.save()
        for command in (f"podman load -i {self.file}", f"podman pull oci-archive:{self.file}:1"):
            with self.subTest(command):
                box.run(f"podman rmi -af; {command}")
                self.check_podman(self.name)

    def test_podman_signature_and_gzip(self):
        self.save("--sign-key key.pem --compression gzip")
        box.run(f"podman pull oci-archive:{self.file}:1")
        self.check_podman(self.name)

    def test_docker(self):
        for more in ("", "--sign-key key.pem"):
            with self.subTest(more):
                self.save(more)
                with tempfile.TemporaryDirectory() as directory:
                    docker("cp", f"{box.name}:/work/{self.file}", directory)
                    docker("load", "-i", f"{directory}/{self.file}")
                config = json.loads(
                    docker("image", "inspect", self.name))[0]["Config"]
                docker("rmi", self.name)
                self.assertEqual(["/args.wasm"], config["Entrypoint"])
                self.assertEqual(["one", "two words"], config["Cmd"])

    def test_containerd(self):
        digest = self.save("--sign-key key.pem")
        box.run(
            f"ctr images import --local --snapshotter native --platform wasip1/wasm {self.file}")
        self.assertIn(digest, box.run(f"ctr images ls name=={self.name}"))

    def test_skopeo(self):
        digest = self.save("--sign-key key.pem")
        name = f"{REGISTRY}/test/skopeo-copy:1"
        box.run(
            f"skopeo copy --preserve-digests oci-archive:{self.file}:1 docker://{name}")
        self.assertEqual(digest, box.run(
            f"oras resolve --plain-http {name}").strip())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tests", nargs="*",
                        help="such as Images or Images.test_wkg. By default all")
    parser.add_argument("--packages", type=pathlib.Path, default=ROOT / "build/packages",
                        help="with the packages for Fedora")
    parser.add_argument("--downloads", default=ROOT / "build/oci-tools",
                        help="where the other tools are kept")
    parser.add_argument("--sdk-tools", type=pathlib.Path, default=SDK_TOOLS)
    parser.add_argument("--keep", action="store_true",
                        help="do not remove the container")
    options = parser.parse_args()
    options.packages = options.packages.resolve()

    sys.path.insert(0, str(options.sdk_tools))
    import oci_tools
    from oci_tools import REGISTRY, docker

    unittest.main(argv=[sys.argv[0], "-v", *options.tests])
