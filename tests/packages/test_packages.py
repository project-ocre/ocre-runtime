#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Test the packages for Linux in a clean container of Docker, with systemd.

A restart of the container is a restart of the system: systemd ends all the
programs, and starts the services again. Check docs/tests/PackageTests.md.
"""

import argparse
import http.server
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import unittest

ROOT = pathlib.Path(__file__).parents[2]

IMAGES = {
    "deb": ["debian:12", "debian:13", "ubuntu:22.04", "ubuntu:24.04", "ubuntu:26.04"],
    "rpm": ["fedora:44", "fedora:45"],
}

# These images do not have systemd. It needs to write to the control groups. This runs again after each restart.
INSTALL_SYSTEMD = {
    # The images also have a policy to never start a service. A normal system does not have it.
    "deb": "apt-get update && apt-get install -y --no-install-recommends systemd systemd-sysv man-db procps && "
           "rm -f /usr/sbin/policy-rc.d",
    "rpm": "dnf install -y systemd procps-ng man-db",
}
# Sometimes, a mirror of the distribution has a wrong file. Later, there can be another mirror.
FORGET_MIRRORS = {
    "deb": "apt-get clean",
    "rpm": "dnf clean all",
}
START_SYSTEMD = "mount -o remount,rw /sys/fs/cgroup && exec /sbin/init"

args = None
image = None


# Docker or Podman, which has the same commands
ENGINE = os.environ.get("CONTAINER_ENGINE") or (
    "docker" if shutil.which("docker") else "podman")


def docker(*arguments, check=True):
    result = subprocess.run([ENGINE, *arguments], text=True, stdin=subprocess.DEVNULL,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if check and result.returncode:
        raise AssertionError(f"docker {' '.join(arguments)}:\n{result.stdout}")
    return result


def url():
    """The image, for the containers"""
    return f"http://host.docker.internal:{server.server_address[1]}/cli.wasm"


class PackageTest:
    """The steps are in one test, because each one continues where the previous one ended"""

    # Name of the package, and the other one
    package = None
    other = None
    service = None
    maxDiff = None

    def setUp(self):
        self.machine = f"test-{self.package}-{image.replace(':', '-')}"
        docker("rm", "-f", self.machine, check=False)
        self.addCleanup(docker, "rm", "-f", self.machine, check=False)
        platform = ["--platform", args.platform] if args.platform else []
        install = (f"for i in 1 2 3; do {{ {INSTALL_SYSTEMD[args.kind]}; }} && break; "
                   f"{FORGET_MIRRORS[args.kind]}; sleep 20; done")
        # What systemd needs, and not more. The other services of the image are not useful here.
        docker("run", "-d", "--name", self.machine, *platform, "--cap-add", "SYS_ADMIN", "--security-opt",
               "apparmor=unconfined", "--security-opt", "seccomp=unconfined", "--cgroupns", "private",
               "--tmpfs", "/run", "--tmpfs", "/run/lock", "--stop-signal", "SIGRTMIN+3",
               "--add-host", "host.docker.internal:host-gateway", "-e", "container=docker",
               "-v", f"{args.directory}:/packages:ro", image, "sh", "-c",
               f"[ -x /sbin/init ] || {{ {install}; }}; {START_SYSTEMD}")
        self.wait_for_system(600)

    def run_command(self, command, check=True, user="root"):
        result = docker("exec", "-u", user, self.machine,
                        "sh", "-c", command, check=False)
        if check:
            self.assertEqual(0, result.returncode,
                             f"{command}:\n{result.stdout}")
        return result.stdout

    def wait_for(self, function, message, timeout=30):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if function():
                return
            time.sleep(0.2)
        self.fail(f"{message}\n" + self.run_command(
            f"systemctl status {self.service}; journalctl --no-pager -n 50", check=False))

    def wait_for_system(self, timeout=60):
        def is_ready():
            state = docker("exec", self.machine, "systemctl",
                           "is-system-running", check=False).stdout.strip()
            # In a container, some of the services of the system can fail
            return state in ("running", "degraded")
        deadline = time.monotonic() + timeout
        while not is_ready():
            running = docker("inspect", "-f", "{{.State.Running}}",
                             self.machine).stdout.strip() == "true"
            if not running or time.monotonic() > deadline:
                self.fail("systemd does not start:\n" +
                          docker("logs", self.machine).stdout)
            time.sleep(0.5)

    def shut_down(self):
        """The system stops, and starts again"""
        docker("restart", "-t", "60", self.machine)
        self.wait_for_system()

    def lose_power(self):
        docker("kill", self.machine)
        docker("start", self.machine)
        self.wait_for_system()

    def install(self, package, reinstall=False):
        if args.kind == "deb":
            option = "--reinstall" if reinstall else ""
            # The packages that it needs come from the distribution
            self.run_command(f"DEBIAN_FRONTEND=noninteractive apt-get install -y {option} "
                             f"/packages/{package}_*_$(dpkg --print-architecture).deb")
        else:
            # The daemon and daemonless cannot be installed together
            action = "reinstall" if reinstall else "install --allowerasing"
            self.run_command(
                f"dnf {action} -y /packages/{package}-[0-9]*.$(uname -m).rpm")

    def remove(self):
        # Something of the other package, which was already removed, is there until it is purged
        self.run_command(f"apt-get purge -y {self.package} {self.other}" if args.kind == "deb"
                         else f"dnf remove -y {self.package}")

    def list_files(self):
        return self.run_command(f"dpkg -L {self.package}" if args.kind == "deb"
                                else f"rpm -ql {self.package}").splitlines()

    def statuses(self):
        lines = self.run_command("ocre ps").splitlines()
        return {name: status.strip() for name, status, _ in (line.split("\t") for line in lines[1:])}

    def count_runs(self, name):
        return self.run_command(f"ocre logs {name}").count("hello\n")

    def property(self, name):
        return self.run_command(f"systemctl show -P {name} {self.service}").strip()

    def check_installed(self):
        version = (ROOT / "src/common/version.h").read_text().split('"')[1]
        self.assertIn(f"Ocre version: {version}\n",
                      self.run_command("ocre version"))
        files = self.list_files()
        for path in ("/usr/bin/ocre", f"/usr/lib/systemd/system/{self.service}",
                     "/usr/share/man/man1/ocre.1.gz", f"/usr/share/doc/{self.package}/copyright"):
            self.assertIn(path, files)
        # Nothing for developers
        self.assertEqual([], [path for path in files if path.endswith(
            (".a", ".h", ".so", ".cmake"))])
        # Some of the images never install manual pages
        self.assertEqual("", self.run_command(
            f"systemd-analyze verify --man=no {self.service} 2>&1 | grep {self.service} || true"))
        self.assertEqual("700 root:root\n", self.run_command(
            "stat -c '%a %U:%G' /var/lib/ocre"))

    def check_service(self):
        # Debian starts the services when they are installed. In Fedora, the user decides.
        if args.kind == "deb":
            self.assertEqual("enabled", self.property("UnitFileState"))
        else:
            self.assertEqual("disabled", self.property("UnitFileState"))
            self.assertEqual("inactive", self.property("ActiveState"))
            self.run_command(f"systemctl enable --now {self.service}")
        self.wait_for(lambda: self.property("ActiveState")
                      == "active", "The service does not start")

    def check_other_users(self):
        raise NotImplementedError

    def create_containers(self):
        self.run_command(f"ocre pull {url()}")
        for policy in ("no", "on-failure", "always", "unless-stopped"):
            for name in (policy, f"killed-{policy}"):
                self.run_command(f"ocre run -d -n {name} --restart {policy} -v data:/data "
                                 "cli.wasm out hello wait")
                self.wait_for(lambda name=name: self.count_runs(
                    name) == 1, "There is no output")
        self.kill_containers()

    def kill_containers(self):
        for policy in ("no", "on-failure", "always", "unless-stopped"):
            self.run_command(
                f"ocre kill killed-{policy}; ocre wait killed-{policy}")

    def assertStarted(self):
        self.assertEqual({
            "no": "STOPPED", "killed-no": "STOPPED",
            "on-failure": "STOPPED", "killed-on-failure": "STOPPED",
            "always": "RUNNING", "killed-always": "RUNNING",
            "unless-stopped": "RUNNING", "killed-unless-stopped": "STOPPED",
        }, self.statuses())
        self.assertEqual("active", self.property("ActiveState"))

    def test_package(self):
        self.install(self.package)
        self.check_installed()
        self.check_service()
        self.check_other_users()
        self.create_containers()

        self.shut_down()
        self.assertStarted()
        # They were told to end, so this is known
        self.assertEqual("15\n", self.run_command(
            "cat /var/lib/ocre/containers/no/status"))
        self.wait_for(lambda: self.count_runs("always") ==
                      2, "It did not start again")

        # Nobody can tell anything to them
        self.run_command("ocre start no")
        self.kill_containers()
        self.lose_power()
        self.assertStarted()
        self.assertEqual("-1\n", self.run_command(
            "cat /var/lib/ocre/containers/no/status"))

        self.check_failures()

        # An update is the same as a restart of the system
        self.run_command("ocre start no")
        self.kill_containers()
        self.install(self.package, reinstall=True)
        self.wait_for(lambda: self.statuses()[
                      "killed-always"] == "RUNNING", "The containers do not start after the update")
        self.assertStarted()
        self.assertEqual(
            "", self.run_command("ls -l /proc/[0-9]*/exe 2> /dev/null | grep 'ocre.*deleted' || true"))

        # The other package finds the same containers, and then this one again
        self.replace(self.other)
        self.replace(self.package)

        # Also the ones that were not started by the service
        self.run_command("ocre start no")
        self.remove()
        self.assertEqual("", self.run_command("pgrep -a ocre || true"))
        self.assertEqual("not-found", self.property("LoadState"))
        self.assertEqual("", self.run_command(
            "find /etc/systemd /usr/lib/systemd /usr/bin -name 'ocre*'"))
        self.assertIn("always\n", self.run_command(
            "ls /var/lib/ocre/containers"))
        self.assertEqual("data\n", self.run_command(
            "ls /var/lib/ocre/volumes"))

    def check_failures(self):
        raise NotImplementedError

    def replace(self, package):
        """Install the other package. The one that is there is removed."""
        self.install(package)
        service = "ocred.service" if package == "ocre-daemon" else "ocre.service"
        if args.kind == "rpm":
            # Nothing is left of the first one
            self.assertEqual("", self.run_command("pgrep -a ocre || true"))
            self.run_command(f"systemctl enable --now {service}")
        self.wait_for(lambda: self.statuses()["always"] == "RUNNING",
                      f"{package} does not start the containers")
        found = self.run_command("command -v ocred || true")
        self.assertEqual(package == "ocre-daemon", found != "")


class Daemon(PackageTest, unittest.TestCase):
    package = "ocre-daemon"
    other = "ocre-daemonless"
    service = "ocred.service"

    def check_other_users(self):
        self.assertEqual("600 root:root\n", self.run_command(
            "stat -c '%a %U:%G' /run/ocre/ocre.sock"))
        for command in ("ocre ps", "ocre run cli.wasm", "ocre pull http://localhost/a.wasm"):
            output = self.run_command(
                command + " && echo SUCCESS", check=False, user="nobody")
            self.assertIn("Permission denied", output)
            self.assertNotIn("SUCCESS", output)

    def check_failures(self):
        # The containers do not notice that the daemon crashes, and the next one controls them
        pid = self.property("MainPID")
        before = self.run_command("pgrep -x ocred").split()
        self.run_command(f"kill -KILL {pid}")
        self.wait_for(lambda: self.property("MainPID") not in (
            "0", pid) and self.property("ActiveState") == "active", "The daemon does not start again")
        self.assertStarted()
        after = self.run_command("pgrep -x ocred").split()
        self.assertEqual(set(before) - {pid},
                         set(after) - {self.property("MainPID")})


class Daemonless(PackageTest, unittest.TestCase):
    package = "ocre-daemonless"
    other = "ocre-daemon"
    service = "ocre.service"

    def check_other_users(self):
        for command in ("ocre ps", "ocre pull http://localhost/a.wasm"):
            output = self.run_command(
                command + " && echo SUCCESS", check=False, user="nobody")
            self.assertIn(
                "Failed to use working directory '/var/lib/ocre': Permission denied\n", output)
            self.assertNotIn("SUCCESS", output)
        # But they can have their own containers
        self.assertTrue(self.run_command(f"mkdir /tmp/mine && cd /tmp/mine && ocre -w . pull {url()} && "
                                         "ocre -w . run --rm cli.wasm out hello", user="nobody").endswith("hello\n"))

    def check_failures(self):
        # A container that fails to start does not stop the others
        directory = "/var/lib/ocre/containers/broken"
        self.run_command("ocre run -d -n broken --restart always cli.wasm wait && ocre shutdown && "
                         f"mkdir {directory}/ctl")
        self.run_command(f"systemctl restart {self.service}")
        self.assertIn("Failed to start container 'broken'\n", self.run_command(
            f"journalctl --no-pager -o cat -u {self.service}"))
        self.assertEqual("STOPPED", self.statuses()["broken"])
        self.run_command("ocre rm broken")
        self.assertStarted()


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        data = (pathlib.Path(images.name) / "cli.wasm").read_bytes()
        self.send_response(200)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, *arguments):
        pass


def main():
    global args, image, images, server

    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("kind", choices=IMAGES)
    parser.add_argument("--image", action="append",
                        help="distribution, such as debian:12. The default is all of them")
    parser.add_argument(
        "--platform", help="for Docker, such as linux/arm64. The default is the one of this computer")
    parser.add_argument("--directory", type=pathlib.Path, default=ROOT / "build" / "packages",
                        help="where the packages are")
    args, others = parser.parse_known_args()
    args.directory = args.directory.resolve()

    images = tempfile.TemporaryDirectory()
    subprocess.run([sys.executable, ROOT / "tests/system/cli/test_cli.py",
                   "image", f"{images.name}/cli.wasm"], check=True)
    server = http.server.ThreadingHTTPServer(("0.0.0.0", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()

    success = True
    for image in args.image or IMAGES[args.kind]:
        print(f"===== {image} =====", flush=True)
        test = unittest.main(argv=[sys.argv[0], *others],
                             verbosity=2, exit=False)
        success = success and test.result.wasSuccessful() and test.result.testsRun > 0
    sys.exit(0 if success else 1)


if __name__ == "__main__":
    main()
