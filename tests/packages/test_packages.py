#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Test the packages for Linux in a clean container of Docker, with systemd.

A restart of the container is a restart of the system: systemd ends all the
programs, and starts the services again. Check docs/contributing/tests/PackageTests.md.
"""

import argparse
import contextlib
import hashlib
import http.server
import json
import os
import pathlib
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import textwrap
import threading
import time
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.append(str(ROOT / "tests"))

import parallel  # noqa: E402 pylint: disable=wrong-import-position

IMAGES = {
    "deb": ["debian:13", "ubuntu:24.04", "ubuntu:26.04"],
    "rpm": ["fedora:44", "fedora:45"],
}

# The main server of Fedora, and not the list of the mirrors. Check packages/build_in_container.sh, which does the same.
FEDORA = "https://dl.fedoraproject.org/pub/fedora/linux"
MAIN_SERVER = {
    "deb": "",
    "rpm": "--repo=fedora --repo=updates --setopt=fedora.metalink= --setopt=updates.metalink= "
           f"--setopt='fedora.baseurl={FEDORA}/releases/$releasever/"
           "Everything/$basearch/os/' "
           f"--setopt='updates.baseurl={FEDORA}/updates/$releasever/"
           "Everything/$basearch/'",
}
# These images do not have systemd
INSTALL_SYSTEMD = {
    # The images also have a policy to never start a service, and some never install manual pages. A normal system does
    # not have this.
    "deb": "apt-get update && apt-get install -y --no-install-recommends systemd systemd-sysv man-db procps sudo && "
           "rm -f /usr/sbin/policy-rc.d /etc/dpkg/dpkg.cfg.d/excludes && "
           # In Ubuntu 26.04, it is not in the base system anymore
           "{ command -v newgrp || apt-get install -y --no-install-recommends util-linux-extra; }",
    "rpm": "sed -i /nodocs/d /etc/dnf/dnf.conf && dnf install -y {server} systemd procps-ng man-db sudo util-linux",
}
# Sometimes, a mirror of the distribution has a wrong file. Later, there can be another mirror.
FORGET_MIRRORS = {
    "deb": "apt-get clean",
    "rpm": "dnf clean all",
}
# The manual pages of the command: it, and the virtual files with the drivers that work on Linux
MANUALS = ["ocre.1", "ocre-vfs.7", "ocre-vfs-mounting.7", *(f"ocre-vfs-{driver}.7" for driver in (
    "bind", "gpio", "messages", "mmio", "net", "null", "pipe", "random", "stream", "tcp_client", "tcp_server", "timer", "timerfd"))]

# Everything that is in each package, except for its manual pages and licenses
FILES = {
    "ocre-client": ["/usr/bin/ocre"],
    "ocre-server": ["/usr/bin/ocred", "/usr/lib/systemd/system/ocred.service", "/usr/lib/sysusers.d/ocre.conf"],
    "ocre-daemonless": ["/usr/bin/ocre", "/usr/lib/systemd/system/ocre@.service"],
}
PACKAGE_MANUALS = {
    "ocre-client": MANUALS,
    "ocre-server": ["ocred.8"],
    "ocre-daemonless": MANUALS,
}

# It needs to write to the control groups. This runs again after each restart.
START_SYSTEMD = "mount -o remount,rw /sys/fs/cgroup && exec /sbin/init"

args = None
image = None
# The same distribution with systemd, for all the tests
prepared = None


# Docker or Podman, which has the same commands
ENGINE = os.environ.get("CONTAINER_ENGINE") or (
    "docker" if shutil.which("docker") else "podman")


def docker(*arguments, check=True, stdin=subprocess.DEVNULL):
    result = subprocess.run([ENGINE, *arguments], text=True, stdin=stdin,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if check and result.returncode:
        raise AssertionError(f"docker {' '.join(arguments)}:\n{result.stdout}")
    return result


def url():
    """The image, for the containers"""
    return f"http://host.docker.internal:{server.server_address[1]}/cli.tar"


def platform():
    return ["--platform", args.platform] if args.platform else []


def setUpModule():
    """Install systemd only once for each distribution"""
    global prepared

    prepared = machine_name("packages")
    # A test that was interrupted leaves them
    docker("rm", "-f", prepared, check=False)
    docker("rmi", "-f", prepared, check=False)
    unittest.addModuleCleanup(docker, "rmi", "-f", prepared, check=False)
    again = f"{FORGET_MIRRORS[args.kind]}; sleep 20"
    # The last time, without the mirrors
    attempts = [INSTALL_SYSTEMD[args.kind].replace("{server}", server)
                for server in ("", "", MAIN_SERVER[args.kind])]
    install = " || ".join(
        [f"{{ {attempts[0]}; }}", *(f"{{ {again}; {attempt}; }}" for attempt in attempts[1:])])
    try:
        docker("run", "--name", prepared,
               *platform(), image, "sh", "-c", install)
        docker("commit", prepared, prepared)
    finally:
        docker("rm", "-f", prepared, check=False)


def machine_name(name):
    # Two images can only differ in what is not allowed in a name
    hexadecimal = hashlib.sha256(image.encode()).hexdigest()
    return f"test-{name}-{re.sub('[^a-z0-9]+', '-', image.lower())}-{hexadecimal[:8]}"


def documentation(page, section):
    """The commands and the files in a section of the documentation, without its smaller sections"""
    text = (ROOT / "docs/using" / page).read_text(encoding="utf-8")
    text = re.split(
        r"\n##+ ", re.split(rf"\n##+ {re.escape(section)}\n", text)[1])[0]
    # In a list, they are indented
    return [textwrap.dedent(block) for block in re.findall(r"^ *```\w+\n(.*?)^ *```$", text, re.DOTALL | re.MULTILINE)]


class Machine:
    """A computer with systemd, which is a container of Docker.

    Alice uses Ocre. Bob is another user of the same computer."""

    def start_machine(self, name, *options):
        self.machine = machine_name(name)
        docker("rm", "-f", self.machine, check=False)
        self.addCleanup(docker, "rm", "-f", self.machine, check=False)
        # What systemd needs, and not more. The other services of the image are not useful here.
        docker("run", "-d", "--name", self.machine, *platform(), "--cap-add", "SYS_ADMIN", "--security-opt",
               "apparmor=unconfined", "--security-opt", "seccomp=unconfined", "--cgroupns", "private",
               "--tmpfs", "/run", "--tmpfs", "/run/lock", "--stop-signal", "SIGRTMIN+3",
               "--add-host", "host.docker.internal:host-gateway", "-e", "container=docker",
               "-v", f"{args.directory}:/packages:ro", *options, prepared, "sh", "-c", START_SYSTEMD)
        self.wait_for_system()
        self.run_command("useradd -m -s /bin/sh alice && useradd -m bob && chmod 700 /home/alice /home/bob && "
                         "echo 'alice ALL=(ALL:ALL) NOPASSWD: ALL' > /etc/sudoers.d/alice")
        # Nobody is there to say yes, or to download the packages
        self.run_command("echo 'APT::Get::Assume-Yes \"true\";' > /etc/apt/apt.conf.d/90yes" if args.kind == "deb"
                         else "echo assumeyes=True >> /etc/dnf/dnf.conf")
        self.run_command("ln -s /packages/*_$(dpkg --print-architecture).deb /packages/*_all.deb ." if args.kind == "deb"
                         else "ln -s /packages/*.$(uname -m).rpm /packages/*.noarch.rpm .", user="alice")
        return self.machine

    def run_command(self, command, check=True, user="root"):
        result = docker("exec", "-u", user, self.machine,
                        "sh", "-c", f"cd; {command}", check=False)
        if check:
            self.assertEqual(0, result.returncode,
                             f"{command}:\n{result.stdout}")
        return result.stdout

    def log_in(self, command):
        """A new session of Alice, with the groups that she has now"""
        return self.run_command(f"su - alice -c {shlex.quote(command)}")

    def install_as_documented(self, section):
        """Run the commands of the documentation exactly as they are there. Returns the ones that are the same in all
        the distributions."""
        deb, rpm, *commands = documentation("Packages.md", section)
        self.log_in(deb if args.kind == "deb" else rpm)
        return commands

    def as_alice(self, command):
        return self.run_command(command, user="alice")

    def fails(self, command, message, user):
        # In one stream, because Docker does not keep the order between two
        output = self.run_command(
            f"{{ {command}; }} 2>&1 && echo SUCCESS", check=False, user=user)
        self.assertIn(message, output)
        self.assertNotIn("SUCCESS", output)

    def stat(self, path):
        return self.run_command(f"stat -c '%a %U:%G' {path}").strip()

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

    def architecture(self, package):
        if args.kind == "deb":
            return "all" if package == "ocre-keys" else "$(dpkg --print-architecture)"
        return "noarch" if package == "ocre-keys" else "$(uname -m)"

    def install(self, *packages, reinstall=False, check=True):
        if args.kind == "deb":
            option = "--reinstall" if reinstall else ""
            files = " ".join(f"/packages/{package}_*_{self.architecture(package)}.deb"
                             for package in packages)
            # The packages that it needs come from the distribution
            return self.run_command(f"DEBIAN_FRONTEND=noninteractive apt-get install -y {option} {files}", check)
        # The client and daemonless cannot be installed together
        action = "reinstall" if reinstall else "install --allowerasing"
        files = " ".join(
            f"/packages/{package}-[0-9]*.{self.architecture(package)}.rpm" for package in packages)
        return self.run_command(f"dnf {action} -y {files}", check)

    def remove(self, *packages):
        self.run_command(
            f"{'apt-get' if args.kind == 'deb' else 'dnf'} remove -y {' '.join(packages)}")

    def purge(self):
        """Something of the packages that were removed, or replaced, can be there until this"""
        if args.kind == "deb":
            self.run_command(
                "dpkg-query -W -f '${Package}\\n' 'ocre*' | xargs -r apt-get purge -y")

    def installed(self):
        """The packages of Ocre that are installed now"""
        names = self.run_command("dpkg-query -W -f '${db:Status-Status} ${Package}\\n' 'ocre*' 2> /dev/null | "
                                 "sed -n 's/^installed //p'" if args.kind == "deb"
                                 else "rpm -qa --qf '%{NAME}\\n' 'ocre*'").split()
        return set(names)

    def list_files(self, package):
        """Without the directories, and without the links for debuggers that rpm adds"""
        command = f"dpkg -L {package}" if args.kind == "deb" else f"rpm -ql {package}"
        return sorted(self.run_command(f"for path in $({command}); do [ -d $path ] || echo $path; done | "
                                       "grep -v /.build-id/").splitlines())

    def check_files(self, package):
        """The package has everything, and nothing for developers or of another package"""
        manuals = [
            f"/usr/share/man/man{name[-1]}/{name}.gz" for name in PACKAGE_MANUALS[package]]
        copyright = f"/usr/share/doc/{package}/copyright"
        self.assertEqual(
            sorted([*FILES[package], *manuals, copyright]), self.list_files(package))
        self.check_manuals(sorted(manuals))
        self.check_licenses(package, copyright)

    def check_manuals(self, manuals):
        """The system can show the manual pages, and they are only about Linux"""
        # The images of Ubuntu have another program in the place of "man", which only tells that there are no pages
        man = "LC_ALL=C.UTF-8 $(command -v man.REAL || echo man)"
        for path in manuals:
            self.assertEqual("", self.run_command(
                f"MANWIDTH=80 {man} --warnings -E UTF-8 -l -Tutf8 -Z {path} 2>&1 > /dev/null"), path)
        # Nothing that only exists on the other systems
        self.assertEqual("", self.run_command(
            "for page in " + " ".join(manuals) +
            "; do zcat $page | grep -HE --label=$page "
            "'NuttX|Zephyr|[Mm]onolithic|MCUmgr|CONFIG_'; done | grep -v https:// || true"))
        # The page of the program has all the commands, and the links between the pages are names of pages
        for page, texts in {
            "ocre": ["container create", "volume rm", "ocre-vfs(7)", "ocre-vfs-mounting(7)"],
            "ocre-vfs": ["ocre-vfs-timer(7)"],
            "ocred": ["ocre(1)"],
        }.items():
            if any(f"/{page}." in path for path in manuals):
                text = self.run_command(f"MANWIDTH=200 {man} {page}")
                for expected in texts:
                    self.assertIn(expected, text)

    def check_licenses(self, package, copyright):
        """The licenses are the ones of what is in the programs, according to the SBOM"""
        path, = args.directory.glob(self.run_command(
            f"cd /packages && ls {package}_*_$(dpkg --print-architecture).deb" if args.kind == "deb"
            else f"cd /packages && ls {package}-[0-9]*.$(uname -m).rpm").strip() + ".spdx.json")
        components = {part["name"] for part in json.loads(path.read_text())["packages"]
                      if part["SPDXID"].startswith("SPDXRef-Component-")}
        licenses = set(re.findall(r"^===== ([\w-]+) =====$",
                                  self.run_command(f"cat {copyright}").replace("== Ocre ==", "== ocre =="), re.MULTILINE))
        # What the build creates is from Ocre, and cloudabi-utils is a part of the runtime engine
        self.assertEqual(
            components - {"generated"}, licenses - {"cloudabi-utils"})

    def statuses(self):
        lines = self.as_alice("ocre ps").splitlines()
        return {name: status.strip() for name, status, _ in (line.split("\t") for line in lines[1:])}

    def count_runs(self, name):
        return self.as_alice(f"ocre logs {name}").count("hello\n")

    def property(self, name):
        return self.run_command(f"systemctl show -P {name} {self.service}").strip()

    def processes(self):
        """The users of the processes of Ocre"""
        return set(self.run_command("ps -e -o user:20=,comm= | awk '$2 ~ /^ocred?(-|$)/ {print $1}'").split())


class PackageTest(Machine):
    """The steps are in one test, because each one continues where the previous one ended"""

    # What the test installs, and what it changes to
    packages = ()
    others = ()
    service = None
    maxDiff = None

    #: How to install it, in the documentation
    section = None

    #: Working directory of the containers of the test, and who it belongs to
    directory = None
    owner = None

    def setUp(self):
        self.start_machine(self.packages[0])

    def check_installed(self):
        self.assertEqual(set(self.packages), self.installed())
        version = (ROOT / "src/common/version.h").read_text().split('"')[1]
        self.assertIn(f"Ocre version: {version}\n",
                      self.run_command("ocre version"))
        # Only the packages of a release have the same version as it. The others are older than it for apt and dnf.
        names = self.run_command(
            "dpkg-query -W -f '${Version}\\n' 'ocre-*'" if args.kind == "deb" else "rpm -qa --qf '%{VERSION}\\n' 'ocre-*'")
        released = f"## [{version}]" in (ROOT / "CHANGELOG.md").read_text()
        for name in filter(None, names.splitlines()):
            self.assertRegex(name, f"^{re.escape(version)}(-1)?$" if released
                             else rf"^{re.escape(version)}~git\d{{12}}\.[0-9a-f]+(-1)?$")
        for package in self.packages:
            self.check_files(package)
        self.assertEqual("", self.run_command(
            f"systemd-analyze verify {self.service} 2>&1 | grep ocre || true"))

    def check_service(self):
        raise NotImplementedError

    def check_users(self):
        raise NotImplementedError

    def create_containers(self):
        for policy in ("no", "on-failure", "always", "unless-stopped"):
            for name in (policy, f"killed-{policy}"):
                self.as_alice(f"ocre run -d -n {name} --restart {policy} -v data:/data "
                              "cli out hello wait")
                self.wait_for(lambda name=name: self.count_runs(
                    name) == 1, "There is no output")
        self.kill_containers()

    def kill_containers(self):
        for policy in ("no", "on-failure", "always", "unless-stopped"):
            self.as_alice(
                f"ocre kill killed-{policy}; ocre wait killed-{policy}")

    def assertStarted(self, no="STOPPED"):
        self.assertEqual({
            "no": no, "killed-no": "STOPPED",
            "on-failure": "STOPPED", "killed-on-failure": "STOPPED",
            "always": "RUNNING", "killed-always": "RUNNING",
            "unless-stopped": "RUNNING", "killed-unless-stopped": "STOPPED",
        }, self.statuses())
        self.assertEqual("active", self.property("ActiveState"))
        # Who runs them, and who has the files
        self.assertIn(self.owner, self.processes())
        self.assertEqual(f"700 {self.owner}:{self.owner}",
                         self.stat(self.directory))
        self.assertEqual("", self.run_command(
            f"find {self.directory} ! -user {self.owner}"))

    def check_status(self, expected):
        self.assertEqual(f"{expected}\n", self.run_command(
            f"cat {self.directory}/containers/no/status"))

    def test_package(self):
        *commands, check = self.install_as_documented(self.section)
        for command in commands:
            self.log_in(command)
        # The last one is the check that it works
        self.assertEqual("ocre ps", check.strip())
        self.assertEqual("ID\tSTATUS\tIMAGE\n", self.log_in(check))
        self.check_installed()
        self.check_service()
        self.as_alice(f"ocre load {url()}")
        self.check_users()
        self.create_containers()

        self.shut_down()
        self.assertStarted()
        # They were told to end, so this is known
        self.check_status("15 stopped")
        self.wait_for(lambda: self.count_runs("always") ==
                      2, "It did not start again")

        # Nobody can tell anything to them
        self.as_alice("ocre start no")
        self.kill_containers()
        self.lose_power()
        # Nobody has stopped it
        self.assertStarted(no="EXITED")
        self.check_status(-1)

        self.check_failures()

        # An update is the same as a restart of the system
        self.as_alice("ocre start no")
        self.kill_containers()
        self.install(*self.packages, reinstall=True)
        self.wait_for(lambda: self.statuses()[
                      "killed-always"] == "RUNNING", "The containers do not start after the update")
        self.assertStarted()
        self.assertEqual(
            "", self.run_command("ls -l /proc/[0-9]*/exe 2> /dev/null | grep 'ocre.*deleted' || true"))

        self.check_other_mode()

        # Also the ones that were not started by the service
        self.as_alice("ocre start no")
        self.check_removal()
        self.assertEqual("not-found", self.property("LoadState"))
        self.assertEqual("", self.run_command(
            "find /etc/systemd /usr/lib/systemd /usr/lib/sysusers.d /usr/bin -name 'ocre*'"))
        self.assertIn("always\n", self.run_command(
            f"ls {self.directory}/containers"))
        self.assertEqual("data\n", self.run_command(
            f"ls {self.directory}/volumes"))

    def check_failures(self):
        raise NotImplementedError

    def check_removal(self):
        raise NotImplementedError

    def list_state(self):
        return self.run_command(f"cd {self.directory} && find . -type f -exec sha256sum {{}} + | sort -k 2 && "
                                "find . -printf '%p %M %u %g\\n' | sort")

    def check_other_mode(self):
        """The two modes know nothing about each other"""
        self.change_mode()
        self.assertEqual(set(self.others), self.installed())
        before = self.list_state()
        self.assertEqual({}, self.statuses())
        self.assertEqual("NAME\n", self.as_alice("ocre volume ls"))
        self.as_alice(f"ocre load {url()} && ocre run -d -n always -v data:/data cli wait && "
                      "ocre kill always && ocre wait always && ocre rm always && ocre volume rm data")
        self.assertEqual(before, self.list_state())
        # Everything is still there
        self.install(*self.packages)
        # The daemon stays next to daemonless until it is removed
        for package in self.installed() - set(self.packages):
            self.remove(package)
        self.run_command(f"systemctl enable --now {self.service}")
        self.wait_for(lambda: self.statuses()["always"] == "RUNNING",
                      "The containers do not start again")
        self.assertStarted()

    def change_mode(self):
        """Install the others, as it is documented"""
        raise NotImplementedError


class Daemon(PackageTest, unittest.TestCase):
    packages = ("ocre-server", "ocre-client")
    others = ("ocre-daemonless",)
    section = "With the daemon"
    service = "ocred.service"
    directory = "/var/lib/ocre"
    owner = "ocre"

    def check_service(self):
        self.assertEqual("enabled", self.property("UnitFileState"))
        self.assertEqual("active", self.property("ActiveState"))
        # It never gives up
        self.assertEqual("0", self.property("StartLimitIntervalUSec"))

        # A user of the system, who cannot log in
        _, _, uid, _, _, home, shell = self.run_command(
            "getent passwd ocre").strip().split(":")
        self.assertLess(int(uid), 1000)
        self.assertEqual("/var/lib/ocre", home)
        self.assertTrue(shell.endswith("/nologin"), shell)
        self.assertEqual({"ocre"}, self.processes())
        self.assertEqual("700 ocre:ocre", self.stat("/var/lib/ocre"))
        self.assertEqual("750 ocre:ocre", self.stat("/run/ocre"))
        self.assertEqual("660 ocre:ocre", self.stat("/run/ocre/ocre.sock"))
        self.assertEqual("ocre.sock\n", self.run_command("ls -A /run/ocre"))

        # Without a new login
        self.assertEqual("ID\tSTATUS\tIMAGE\n", self.run_command(
            "gpasswd -a bob ocre > /dev/null && echo ocre ps | su bob -c 'newgrp ocre' && gpasswd -d bob ocre > /dev/null"))

    def check_not_allowed(self, user):
        for command in ("ocre ps", "ocre run cli", "ocre load http://localhost/a.tar", "ocre logs no"):
            self.fails(command, "Failed to connect to the daemon at '/run/ocre/ocre.sock': Permission denied. Only the "
                       "members of the group 'ocre' can use it. To join it, run 'sudo usermod -aG ocre \"$USER\"' and log "
                       "in again\n", user)

    def check_users(self):
        self.check_not_allowed("bob")
        # Root does not need the group
        self.run_command("ocre ps")

        # The members of the group can only use the socket
        for user in ("alice", "bob"):
            self.fails("ls /var/lib/ocre", "Permission denied", user)
            self.fails("rm -f /run/ocre/ocre.sock", "Permission denied", user)
            self.fails("touch /run/ocre/new", "Permission denied", user)
            self.fails("pkill -x ocred", "not permitted", user)

        self.check_commands()
        self.check_mounts()
        self.check_false_daemon()
        self.check_administrator()

    def check_commands(self):
        """A member of the group can do everything, and the files of the command are the ones of this user"""
        self.assertIn("\ncli:latest ", self.as_alice("ocre images"))
        self.assertEqual("hello\n", self.as_alice(
            "ocre run --rm cli out hello > out.txt; cat out.txt"))
        self.assertEqual("one\n", self.as_alice(
            "echo one > in.txt; ocre run --rm cli cat < in.txt | cat"))
        self.as_alice(
            "ocre run -d -n c -v other:/data cli out hello wait")
        self.assertEqual("ocre", self.stat(
            "/var/lib/ocre/containers/c/config").split()[1].split(":")[0])
        self.assertEqual("NAME\nother\n", self.as_alice("ocre volume ls"))
        self.as_alice("ocre stop c && ocre wait c")
        self.assertEqual("hello\n", self.as_alice(
            "ocre logs c > log.txt; cat log.txt"))
        self.as_alice("ocre rm c && ocre volume rm other")
        self.as_alice(
            f"ocre load -t other {url()} && ocre image rm other")

    def check_mounts(self):
        # The home directory is only for Alice
        self.as_alice("mkdir data && echo hello > data/a.txt")
        message = "The user 'ocre' cannot read '/home/alice/data'\n"
        for command in ("create", "run", "run -d"):
            self.fails(
                f"ocre {command} -n c -v /home/alice/data:/data cli", message, "alice")
        self.assertEqual({}, self.statuses())
        # The service does not hide any directory
        self.as_alice("chmod o+x .")
        self.assertEqual("hello\n", self.as_alice(
            "ocre run --rm -v /home/alice/data:/data cli read /data/a.txt"))
        self.run_command(
            "for i in /srv/data /opt/data /tmp/data; do install -d -o ocre -g ocre $i; done")
        self.as_alice("ocre run --rm -v /srv/data:/srv -v /opt/data:/opt -v /tmp/data:/tmp cli "
                      "write /srv/a.txt 1 write /opt/a.txt 2 write /tmp/a.txt 3")
        self.assertEqual("1\n2\n3\nocre\n", self.run_command(
            "cat /srv/data/a.txt /opt/data/a.txt /tmp/data/a.txt; stat -c %U /srv/data/a.txt"))
        # The permission is checked again when it starts
        self.as_alice(
            "ocre create -n c -v /home/alice/data:/data cli && chmod o-x .")
        self.fails("ocre start c", message, "alice")
        self.as_alice("ocre rm c")

    def check_false_daemon(self):
        """Bob waits for somebody who connects to his daemon by mistake"""
        self.run_command("rm -rf /tmp/bob && ocred -w /tmp/bob -H /tmp/bob.sock > /dev/null 2>&1 & "
                         "for i in $(seq 50); do [ -S /tmp/bob.sock ] && break; sleep 0.1; done; "
                         "chmod 666 /tmp/bob.sock", user="bob")
        for user in ("alice", "root"):
            self.fails("ocre -H /tmp/bob.sock ps",
                       "The control socket belongs to another user", user)
        self.run_command("ocre -H /tmp/bob.sock ps", user="bob")
        self.run_command("pkill -u bob -x ocred")
        self.wait_for(lambda: self.processes() ==
                      {"ocre"}, "The daemon of Bob is still there")

    def check_administrator(self):
        """What the documentation says about ports and devices"""
        def status(name):
            return self.run_command(f"grep {name}: /proc/{self.property('MainPID')}/status").split()[1:]
        self.assertEqual(["1"], status("NoNewPrivs"))
        self.assertEqual(["0000000000000000"], status("CapEff"))
        group = self.run_command("getent group dialout").split(":")[2]
        self.assertNotIn(group, status("Groups"))

        lines = next(block for block in documentation("Packages.md", "Security of the daemon")
                     if block.startswith("[Service]"))
        directory = "/etc/systemd/system/ocred.service.d"
        self.run_command(f"mkdir {directory} && printf '%s' '{lines}' > {directory}/override.conf && "
                         "usermod -aG dialout ocre && systemctl daemon-reload && systemctl restart ocred.service")
        # CAP_NET_BIND_SERVICE
        self.assertEqual([f"{1 << 10:016x}"], status("CapEff"))
        self.assertIn(group, status("Groups"))
        self.run_command(f"rm -r {directory} && systemctl daemon-reload && gpasswd -d ocre dialout && "
                         "systemctl restart ocred.service")

    def check_failures(self):
        # The containers do not notice that the daemon crashes, and the next one controls them
        pid = self.property("MainPID")
        before = self.run_command("pgrep '^ocre'").split()
        self.run_command(f"kill -KILL {pid}")
        self.wait_for(lambda: self.property("MainPID") not in (
            "0", pid) and self.property("ActiveState") == "active", "The daemon does not start again")
        self.assertStarted(no="EXITED")
        after = self.run_command("pgrep '^ocre'").split()
        self.assertEqual(set(before) - {pid},
                         set(after) - {self.property("MainPID")})

    def change_mode(self):
        # The daemon does not notice it, and works next to the other mode until it is removed
        pid = self.property("MainPID")
        self.install("ocre-daemonless")
        self.assertEqual({"ocre-server", "ocre-daemonless"}, self.installed())
        self.assertEqual(pid, self.property("MainPID"))
        self.assertEqual({"ocre"}, self.processes())
        self.assertIn("Mode: daemonless\n", self.run_command("ocre version"))
        self.remove("ocre-server")
        self.assertEqual(set(), self.processes())

    def check_removal(self):
        # Also if the daemon has failed, and only its containers are left
        self.run_command("mkdir -p /run/systemd/system/ocred.service.d && printf '[Service]\\nRestart=no\\n' > "
                         "/run/systemd/system/ocred.service.d/test.conf && systemctl daemon-reload")
        self.run_command(f"kill -KILL {self.property('MainPID')}")
        self.wait_for(lambda: self.property("ActiveState")
                      == "failed", "The daemon has not failed")
        self.assertEqual({"ocre"}, self.processes())
        self.remove(*self.packages)
        self.purge()
        self.assertEqual(set(), self.processes())
        self.assertEqual("", self.run_command(
            "rm -r /run/systemd/system/ocred.service.d; systemctl daemon-reload"))
        # The files still belong to somebody
        self.assertEqual("700 ocre:ocre", self.stat("/var/lib/ocre"))
        self.assertEqual("", self.run_command(
            "ls -d /run/ocre 2> /dev/null || true"))


class Daemonless(PackageTest, unittest.TestCase):
    packages = ("ocre-daemonless",)
    others = ("ocre-server", "ocre-client")
    section = "Without a daemon"
    service = "ocre@alice.service"
    directory = "/home/alice/.local/share/ocre"
    owner = "alice"

    def check_service(self):
        # Nothing of the daemon
        self.assertEqual("", self.run_command(
            "getent passwd ocre; getent group ocre; ls -d /var/lib/ocre /run/ocre 2> /dev/null; true"))
        # Nothing runs until the administrator chooses the users
        self.assertEqual("", self.run_command(
            "systemctl list-units --plain --no-legend 'ocre*'; find /etc/systemd -name 'ocre*'"))
        self.run_command(
            "systemctl enable --now ocre@alice.service ocre@root.service")
        self.assertEqual("active", self.property("ActiveState"))

    def check_users(self):
        self.assertEqual("700 alice:alice", self.stat(self.directory))

        # Each user has different containers, also root. With "-E", root gets the environment of Alice.
        for command in ("sudo ocre", "sudo -E ocre", "sudo HOME=/home/alice ocre",
                        "sudo XDG_DATA_HOME=/home/alice/data ocre"):
            self.assertEqual("ID\tSTATUS\tIMAGE\n",
                             self.as_alice(f"{command} ps"))
            self.assertEqual("", self.run_command(
                "find /home/alice -user root"), command)
        self.assertEqual("700 root:root", self.stat(
            "/root/.local/share/ocre"))
        # What the documentation says about the variable
        self.as_alice("OCRE_WORKDIR=/home/alice/third sudo ocre ps && [ ! -e third ] && "
                      "OCRE_WORKDIR=/home/alice/third ocre ps && [ -d third/images ] && rm -r third")
        for user in ("root", "bob"):
            self.run_command(f"ocre load {url()} && ocre run -d -n {user} --restart always cli out hello wait",
                             user=user)
            self.assertIn(f"{user}\tRUNNING", self.run_command(
                "ocre ps", user=user))
        self.assertEqual({}, self.statuses())
        self.assertEqual({"root", "bob"}, self.processes())
        self.fails(f"ocre -w {self.directory} ps", "Permission denied", "bob")

        # The user "nobody" has no home directory
        self.fails(
            "ocre ps", "Use the option '-w' to choose another working directory\n", "nobody")

    def check_failures(self):
        # The service is only for the users that the administrator has chosen
        self.assertIn("root\tRUNNING", self.run_command("ocre ps"))
        self.assertIn("bob\tSTOPPED", self.run_command("ocre ps", user="bob"))

        # From another PID namespace, it cannot stop the container, and this is not a success
        self.fails("unshare --pid --fork ocre shutdown",
                   "There can be containers that are still running\n", "root")
        self.assertIn("root\tRUNNING", self.run_command("ocre ps"))

        # A container that fails to start does not stop the others
        directory = f"{self.directory}/containers/broken"
        self.as_alice("ocre run -d -n broken --restart always cli wait && ocre shutdown && "
                      f"mkdir {directory}/ctl")
        self.run_command(f"systemctl restart {self.service}")
        self.assertIn("Failed to start the supervisor of container 'broken'\n", self.run_command(
            f"journalctl --no-pager -o cat -u {self.service}"))
        self.assertEqual("STOPPED", self.statuses()["broken"])
        self.as_alice("ocre rm broken")
        self.assertStarted(no="EXITED")

    def change_mode(self):
        # The service also stops the ones that it has not started
        self.as_alice("ocre run -d --rm -n by-hand cli wait")
        self.install("ocre-server", "ocre-client")
        self.assertEqual(set(), self.processes() - {"ocre"})
        self.run_command(
            "systemctl enable --now ocred.service && usermod -aG ocre alice")

    def check_removal(self):
        # Without the service, the containers belong only to the user
        self.run_command("ocre start bob", user="bob")
        self.remove(*self.packages)
        self.purge()
        self.assertEqual({"bob"}, self.processes())
        self.run_command("pkill -u bob -x ocre-supervisor")
        self.wait_for(lambda: not self.processes(),
                      "The container does not stop")


class Remote(Machine, unittest.TestCase):
    """The daemon and its command are on two computers"""

    service = "ocred.service"
    maxDiff = None

    def setUp(self):
        network = machine_name("packages")
        # A test that was interrupted leaves them, and a network that is in use cannot be removed
        docker("rm", "-f", machine_name("device"),
               machine_name("laptop"), check=False)
        docker("network", "rm", network, check=False)
        docker("network", "create", network)
        self.addCleanup(docker, "network", "rm", network, check=False)
        self.device = self.start_machine("device", "--network", network)
        self.address = docker("inspect", "-f", "{{range .NetworkSettings.Networks}}{{.IPAddress}}{{end}}",
                              self.device).stdout.strip()
        self.laptop = self.start_machine("laptop", "--network", network)

    @contextlib.contextmanager
    def on(self, machine):
        """What is inside happens on this computer"""
        before, self.machine = self.machine, machine
        try:
            yield
        finally:
            self.machine = before

    def list_system(self):
        """The users, the groups, the services and the directories of the system. Not the services that systemd only has
        in its memory: the installation of any package can start one for a moment."""
        return self.run_command("getent passwd; getent group; systemctl list-unit-files --no-legend | grep -v ' transient '; "
                                "ls -d /etc/systemd/system/*.wants/* /usr/lib/sysusers.d/* /var/lib/* /run/ocre* 2> /dev/null; true")

    def test_remote(self):
        with self.on(self.device):
            self.assertEqual([], self.install_as_documented("Only the daemon"))
            self.check_daemon_alone()
        with self.on(self.laptop):
            before = self.list_system()
            # The last block is the message without a daemon
            message, = self.install_as_documented("Only the command")
            self.check_client_alone(before, message)

        self.share_key()
        with self.on(self.laptop):
            self.check_remote_control()
        with self.on(self.device):
            self.check_next_to_daemonless()
            self.check_order_of_removal()
        with self.on(self.laptop):
            self.remove("ocre-client")
            self.purge()
            self.assertEqual(set(), self.installed())
            self.assertEqual(before, self.list_system())

    def check_daemon_alone(self):
        self.assertEqual({"ocre-server"}, self.installed())
        self.check_files("ocre-server")
        self.assertEqual("", self.run_command("command -v ocre || true"))
        self.assertEqual("active", self.property("ActiveState"))
        self.assertEqual("enabled", self.property("UnitFileState"))
        self.assertEqual({"ocre"}, self.processes())

    def check_client_alone(self, before, message):
        self.assertEqual({"ocre-client"}, self.installed())
        self.check_files("ocre-client")
        # It needs nothing of the daemon, and it does not use its libraries
        self.assertEqual(before, self.list_system())
        self.assertNotIn("curl", self.run_command("ldd /usr/bin/ocre"))
        self.assertIn("Mode: daemon\n", self.as_alice("ocre version"))
        self.fails("ocre ps", message, "alice")

    def share_key(self):
        """The key and the service, as in the documentation"""
        with self.on(self.laptop):
            self.log_in(documentation("RemoteControl.md", "With a key")[0])
            key = self.as_alice("cat ocre.key").strip()

        install, lines = documentation(
            "RemoteControl.md", "With the service of the package")
        with self.on(self.device):
            self.as_alice(f"umask 077; echo {key} > ocre.key")
            self.log_in(install)
            directory = "/etc/systemd/system/ocred.service.d"
            self.run_command(f"mkdir {directory} && printf '%s' '{lines}' > {directory}/override.conf && "
                             "systemctl daemon-reload && systemctl restart ocred.service")

    def remote(self, command, check=True):
        """A command of Alice on her laptop, for the daemon on the device"""
        with self.on(self.laptop):
            return self.run_command(
                f"export OCRE_SOCKET=tcp://{self.address}:7376 OCRE_KEY_FILE=~/ocre.key; {command}", check, "alice")

    def check_remote_control(self):
        # It listens a moment after it has started
        with self.on(self.device):
            self.wait_for(lambda: self.remote("ocre ps", check=False) == "ID\tSTATUS\tIMAGE\n",
                          "The laptop cannot use the daemon")
        docker("cp", f"{images.name}/cli.tar", f"{self.laptop}:/srv/cli.tar")
        self.assertIn("Loaded cli:latest\n",
                      self.remote("ocre load /srv/cli.tar"))
        self.assertEqual("hello\n", self.remote("ocre run --rm cli out hello"))
        self.assertEqual("one\n", self.remote(
            "echo one | ocre run --rm cli cat"))
        self.remote("ocre run -d -n web --restart always cli out hello wait")
        self.wait_for(lambda: self.remote("ocre logs web") == "hello\n",
                      "There is no output")
        self.remote("ocre save -o copy.tar cli && test -s copy.tar")
        # Everything runs there, and nothing here
        self.assertEqual(set(), self.processes())
        with self.on(self.device):
            self.assertEqual({"ocre"}, self.processes())

    def check_untouched(self, pid):
        """The daemon and its container were not started again, and the laptop still controls them"""
        self.assertEqual(pid, self.property("MainPID"))
        self.assertEqual("web\tRUNNING\tcli\t1\n",
                         self.remote("ocre ps --porcelain"))
        self.assertEqual("hello\n", self.remote("ocre logs web"))

    def check_next_to_daemonless(self):
        """They are together on the device, and each one has its own containers"""
        pid = self.property("MainPID")
        *_, check = self.install_as_documented("Without a daemon")
        self.assertEqual({"ocre-server", "ocre-daemonless"}, self.installed())
        self.assertEqual("ID\tSTATUS\tIMAGE\n", self.log_in(check))
        self.as_alice(
            f"ocre load {url()} && ocre run -d -n mine cli wait")
        self.assertEqual({"mine": "RUNNING"}, self.statuses())
        self.assertEqual({"alice", "ocre"}, self.processes())
        self.check_untouched(pid)

        # The client takes the place of daemonless, and also gets to the daemon
        self.as_alice("ocre kill mine && ocre rm mine")
        self.install("ocre-client")
        self.assertEqual({"ocre-server", "ocre-client"}, self.installed())
        self.assertEqual("web\tRUNNING\tcli\t1\n",
                         self.run_command("ocre ps --porcelain"))

        # The other way
        self.install("ocre-daemonless")
        self.assertEqual({"ocre-server", "ocre-daemonless"}, self.installed())
        self.check_untouched(pid)

    def check_order_of_removal(self):
        pid = self.property("MainPID")
        self.remove("ocre-daemonless")
        # The two that have the same program, at once
        output = self.install("ocre-client", "ocre-daemonless", check=False)
        self.assertIn("onflicts", output)
        self.assertEqual({"ocre-server"}, self.installed())

        # First the client
        self.install("ocre-client")
        self.install("ocre-client", reinstall=True)
        self.remove("ocre-client")
        self.check_untouched(pid)
        self.remove("ocre-server")
        self.assertEqual(set(), self.processes())

        # First the server
        self.install("ocre-server", "ocre-client")
        self.run_command("systemctl enable --now ocred.service")
        self.wait_for(lambda: "web\tRUNNING" in self.run_command("ocre ps --porcelain", check=False),
                      "The daemon does not start again")
        self.wait_for(lambda: self.remote("ocre logs web") == "hello\nhello\n",
                      "The container does not start again")
        self.remove("ocre-server")
        self.assertEqual({"ocre-client"}, self.installed())
        self.assertEqual(set(), self.processes())
        self.fails(
            "ocre ps", "No such file or directory. Is it running?", "alice")
        self.remove("ocre-client")
        self.purge()
        self.assertEqual("", self.run_command(
            "find /usr/lib/systemd /usr/lib/sysusers.d /usr/bin /usr/share/doc /usr/share/man -name 'ocre*'"))


class Keys(Machine, unittest.TestCase):
    """The public keys of the project, which are only files. The private ones are not here, so the images of the test are
    signed with another key."""

    service = "ocred.service"
    directory = "/etc/ocre/trust"

    def setUp(self):
        self.start_machine("keys")
        self.keys = sorted(path.name for path in (
            ROOT / "packages/keys").glob("*.pem"))

    def create_image(self, name, key=None):
        """An image with this name, in the home directory of Alice. Returns the public key, if it is signed."""
        source = pathlib.Path(images.name) / "cli.tar"
        with tempfile.TemporaryDirectory() as directory:
            tar = pathlib.Path(directory) / f"{name}.tar"
            shutil.copy(source, tar)
            if key:
                private = pathlib.Path(directory) / "private.key"
                subprocess.run(["openssl", "genpkey", "-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-384",
                                "-pkeyopt", "ec_param_enc:named_curve", "-out", private], check=True)
                subprocess.run(["openssl", "pkey", "-in", private, "-pubout",
                                "-out", pathlib.Path(directory) / key], check=True)
                subprocess.run([sys.executable, ROOT / "ocre-sdk/tools/ocre-image", "sign",
                                "--sign-key", private, tar], check=True)
                docker("cp", f"{directory}/{key}",
                       f"{self.machine}:/srv/{key}")
            docker("cp", str(tar), f"{self.machine}:/srv/{name}.tar")
        self.run_command(f"chmod 644 /srv/{name}.tar")

    def trusted(self):
        return self.run_command(f"ls {self.directory}").split()

    def test_keys(self):
        self.create_image("plain")
        self.create_image("signed", "own.pem")

        self.install("ocre-daemonless")
        self.assertEqual({"ocre-daemonless"}, self.installed())
        self.check_not_wanted("ocre-daemonless")
        load = "ocre --only-signed-images load /srv/{}.tar"
        self.fails(load.format("signed"),
                   f"there is no key in '{self.directory}'", "alice")

        deb, rpm = documentation(
            "SignedImages.md", "The keys of the Ocre project")
        self.log_in(deb if args.kind == "deb" else rpm)
        self.check_package()
        self.check_images(load)

        self.check_update()

        # The daemon, which is another user, uses the same ones
        self.install("ocre-server", "ocre-client")
        self.check_not_wanted("ocre-server", "ocre-client")
        self.run_command("usermod -aG ocre alice && mkdir -p /run/systemd/system/ocred.service.d && printf "
                         "'[Service]\\nExecStart=\\nExecStart=/usr/bin/ocred -G ocre --only-signed-images\\n' > "
                         "/run/systemd/system/ocred.service.d/test.conf && systemctl daemon-reload && "
                         "systemctl enable ocred.service && systemctl restart ocred.service")
        self.assertNotIn("refused", self.run_command(
            "journalctl --no-pager -o cat -u ocred.service"))
        self.check_images("ocre load /srv/{}.tar")

        # Without the package, the key of the user is the only one
        self.run_command(f"cp /srv/own.pem {self.directory}")
        self.remove("ocre-keys")
        self.assertEqual(["own.pem"], self.trusted())
        self.as_alice("ocre load /srv/signed.tar")

    def check_not_wanted(self, *packages):
        """The user decides about the keys. The packages of the test are not in a repository, so a recommendation would
        have no effect here."""
        if args.kind == "deb":
            command = "dpkg-query -W -f '${Depends} ${Pre-Depends} ${Recommends} ${Suggests}\\n'"
        else:
            command = "rpm -q --requires --recommends --suggests --supplements --enhances"
        wanted = self.run_command(f"{command} {' '.join(packages)}")
        # To see that this shows them
        self.assertIn("libc", wanted)
        self.assertNotIn("ocre-keys", wanted)

    def check_package(self):
        self.assertEqual({"ocre-daemonless", "ocre-keys"}, self.installed())
        self.assertEqual(["ocre-images-p384.pem",
                         "ocre-images-p521.pem"], self.keys)
        self.assertEqual(sorted([*(f"{self.directory}/{key}" for key in self.keys), "/usr/share/doc/ocre-keys/copyright"]),
                         self.list_files("ocre-keys"))
        self.assertEqual("755 root:root", self.stat(self.directory))
        for key in self.keys:
            path = f"{self.directory}/{key}"
            self.assertEqual("644 root:root", self.stat(path))
            self.assertEqual((ROOT / "packages/keys" / key).read_text(),
                             self.run_command(f"cat {path}"))

    def check_images(self, load):
        """The keys are valid, so the reason is the image, and not the keys"""
        self.fails(load.format("plain"), "The image is not signed", "alice")
        self.fails(load.format(
            "signed"), "is signed with a key that this Ocre does not trust", "alice")
        self.run_command(f"cp /srv/own.pem {self.directory}")
        self.as_alice(load.format("signed"))
        self.assertIn(f"signature: {self.directory}/own.pem\n",
                      self.as_alice("ocre image inspect cli"))
        self.as_alice("ocre image rm cli")
        self.run_command(f"rm {self.directory}/own.pem")

    def check_update(self):
        """A key that the project has withdrawn must not stay. So pretend that the installed version had one more."""
        self.run_command(
            f"cp /srv/own.pem {self.directory}/own.pem && cp /srv/own.pem {self.directory}/old.pem")
        if args.kind == "deb":
            self.run_command(
                f"echo {self.directory}/old.pem >> /var/lib/dpkg/info/ocre-keys.list")
            self.install("ocre-keys", reinstall=True)
            self.assertEqual(
                sorted([*self.keys, "own.pem"]), self.trusted())
        else:
            # rpm has its list in a database. Here, it is enough that it does not know the files as configuration.
            self.assertEqual("", self.run_command("rpm -qc ocre-keys"))
            self.run_command(f"rm {self.directory}/old.pem")
        # A file that somebody has changed is also replaced
        self.run_command(f"echo changed > {self.directory}/{self.keys[0]}")
        self.install("ocre-keys", reinstall=True)
        self.assertEqual(sorted([*self.keys, "own.pem"]), self.trusted())
        self.assertEqual((ROOT / "packages/keys" / self.keys[0]).read_text(),
                         self.run_command(f"cat {self.directory}/{self.keys[0]}"))
        self.run_command(f"rm {self.directory}/own.pem")


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        data = (pathlib.Path(images.name) / "cli.tar").read_bytes()
        self.send_response(200)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, *arguments):
        pass


def run_all(names, arguments):
    """Test all these distributions at the same time, each one with its own process. Returns if all of them succeeded."""
    statuses = parallel.run(
        {name: [sys.executable, __file__, "--image", name, *arguments] for name in names}, sys.stdout)
    failed = ", ".join(name for name, status in statuses.items() if status)
    print(f"FAILED: {failed}" if failed else "All the distributions: OK")
    return not failed


def main():
    global args, image, images, server

    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("kind", choices=IMAGES)
    parser.add_argument("--image", action="append",
                        help="distribution, such as debian:13. The default is all of them, at the same time")
    parser.add_argument(
        "--platform", help="for Docker, such as linux/arm64. The default is the one of this computer")
    parser.add_argument("--directory", type=pathlib.Path, default=ROOT / "build" / "packages",
                        help="where the packages are")
    args, others = parser.parse_known_args()
    args.directory = args.directory.resolve()

    # Each one only once, because its container has its name
    names = list(dict.fromkeys(args.image or IMAGES[args.kind]))
    if len(names) > 1:
        arguments = [args.kind, "--directory", str(args.directory)]
        if args.platform:
            arguments += ["--platform", args.platform]
        sys.exit(0 if run_all(names, [*arguments, *others]) else 1)
    image, = names

    images = tempfile.TemporaryDirectory()
    subprocess.run([sys.executable, ROOT / "tests/system/cli/test_cli.py",
                   "image", f"{images.name}/cli.tar"], check=True)
    server = http.server.ThreadingHTTPServer(("0.0.0.0", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()

    print(f"===== {image} =====", flush=True)
    test = parallel.run_tests(others)
    sys.exit(0 if test.result.wasSuccessful()
             and test.result.testsRun > 0 else 1)


if __name__ == "__main__":
    main()
