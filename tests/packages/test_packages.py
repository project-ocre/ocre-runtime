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
    # The images also have a policy to never start a service, and some never install manual pages. A normal system does
    # not have this.
    "deb": "apt-get update && apt-get install -y --no-install-recommends systemd systemd-sysv man-db procps sudo && "
           "rm -f /usr/sbin/policy-rc.d /etc/dpkg/dpkg.cfg.d/excludes && "
           # In Ubuntu 26.04, it is not in the base system anymore
           "{ command -v newgrp || apt-get install -y --no-install-recommends util-linux-extra; }",
    "rpm": "sed -i /nodocs/d /etc/dnf/dnf.conf && dnf install -y systemd procps-ng man-db sudo util-linux",
}
# Sometimes, a mirror of the distribution has a wrong file. Later, there can be another mirror.
FORGET_MIRRORS = {
    "deb": "apt-get clean",
    "rpm": "dnf clean all",
}
# The manual pages that both packages have: the command, and the virtual files with the drivers that work on Linux
MANUALS = ["ocre.1", "ocre-vfs.7", "ocre-vfs-mounting.7", *(f"ocre-vfs-{driver}.7" for driver in (
    "bind", "gpio", "messages", "mmio", "net", "null", "pipe", "random", "stream", "tcp_client", "tcp_server", "timer", "timerfd"))]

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

    #: How to install it, in the documentation
    section = None

    #: Working directory of the containers of the test, and who it belongs to
    directory = None
    owner = None

    # Alice uses Ocre. Bob is another user of the same computer.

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
        self.run_command("useradd -m -s /bin/sh alice && useradd -m bob && chmod 700 /home/alice /home/bob && "
                         "echo 'alice ALL=(ALL:ALL) NOPASSWD: ALL' > /etc/sudoers.d/alice")
        # Nobody is there to say yes, or to download the packages
        self.run_command("echo 'APT::Get::Assume-Yes \"true\";' > /etc/apt/apt.conf.d/90yes" if args.kind == "deb"
                         else "echo assumeyes=True >> /etc/dnf/dnf.conf")
        self.run_command("ln -s /packages/*_$(dpkg --print-architecture).deb ." if args.kind == "deb"
                         else "ln -s /packages/*.$(uname -m).rpm .", user="alice")

    def run_command(self, command, check=True, user="root"):
        result = docker("exec", "-u", user, self.machine,
                        "sh", "-c", f"cd; {command}", check=False)
        if check:
            self.assertEqual(0, result.returncode,
                             f"{command}:\n{result.stdout}")
        return result.stdout

    def log_in(self, command):
        """A new session of Alice, with the groups that she has now"""
        return self.run_command(f"su - alice -c '{command}'")

    def install_as_documented(self, section):
        """Run the commands of the documentation exactly as they are there. The last one is the check that it works."""
        text = (ROOT / "docs/using/Packages.md").read_text().split(
            f"\n### {section}\n")[1].split("\n## ")[0].split("\n### ")[0]
        deb, rpm, *commands = [
            block.split("```")[0] for block in text.split("```sh\n")[1:]]
        for command in (deb if args.kind == "deb" else rpm, *commands[:-1]):
            self.log_in(command)
        self.assertEqual("ocre ps", commands[-1].strip())
        self.assertEqual("ID\tSTATUS\tIMAGE\n", self.log_in(commands[-1]))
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
        lines = self.as_alice("ocre ps").splitlines()
        return {name: status.strip() for name, status, _ in (line.split("\t") for line in lines[1:])}

    def count_runs(self, name):
        return self.as_alice(f"ocre logs {name}").count("hello\n")

    def property(self, name):
        return self.run_command(f"systemctl show -P {name} {self.service}").strip()

    def processes(self):
        """The users of the processes of Ocre"""
        return set(self.run_command("ps -e -o user:20=,comm= | awk '$2 ~ /^ocred?$/ {print $1}'").split())

    def check_installed(self):
        version = (ROOT / "src/common/version.h").read_text().split('"')[1]
        self.assertIn(f"Ocre version: {version}\n",
                      self.run_command("ocre version"))
        files = self.list_files()
        for path in ("/usr/bin/ocre", f"/usr/lib/systemd/system/{self.service.replace('alice', '')}",
                     f"/usr/share/doc/{self.package}/copyright"):
            self.assertIn(path, files)
        self.check_manuals(files)
        # Nothing for developers
        self.assertEqual([], [path for path in files if path.endswith(
            (".a", ".h", ".so", ".cmake"))])
        self.assertEqual("", self.run_command(
            f"systemd-analyze verify {self.service} 2>&1 | grep ocre || true"))

    def check_manuals(self, files):
        """The manual pages are the ones of the documentation, and the system can show them"""
        manuals = sorted(
            path for path in files if "/man/man" in path and path.endswith(".gz"))
        self.assertEqual(sorted(
            f"/usr/share/man/man{name[-1]}/{name}.gz" for name in self.manuals), manuals)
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
        page = self.run_command(f"MANWIDTH=200 {man} ocre")
        for text in ("container create", "volume rm", "ocre-vfs(7)", "ocre-vfs-mounting(7)"):
            self.assertIn(text, page)
        self.assertIn("ocre-vfs-timer(7)",
                      self.run_command(f"MANWIDTH=200 {man} ocre-vfs"))

    def check_service(self):
        raise NotImplementedError

    def check_users(self):
        raise NotImplementedError

    def create_containers(self):
        for policy in ("no", "on-failure", "always", "unless-stopped"):
            for name in (policy, f"killed-{policy}"):
                self.as_alice(f"ocre run -d -n {name} --restart {policy} -v data:/data "
                              "cli.wasm out hello wait")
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
        self.install_as_documented(self.section)
        self.check_installed()
        self.check_service()
        self.as_alice(f"ocre pull {url()}")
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
        self.install(self.package, reinstall=True)
        self.wait_for(lambda: self.statuses()[
                      "killed-always"] == "RUNNING", "The containers do not start after the update")
        self.assertStarted()
        self.assertEqual(
            "", self.run_command("ls -l /proc/[0-9]*/exe 2> /dev/null | grep 'ocre.*deleted' || true"))

        self.check_other_package()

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

    def check_other_package(self):
        """The two packages know nothing about each other. The one that is there is removed."""
        self.install(self.other)
        self.assertEqual(set(), self.processes() - {"ocre"})
        before = self.list_state()
        if self.other == "ocre-daemon":
            self.run_command(
                "systemctl enable --now ocred.service && usermod -aG ocre alice")
        else:
            self.assertEqual(set(), self.processes())
        self.assertEqual(self.other == "ocre-daemon",
                         self.run_command("command -v ocred || true") != "")
        self.assertEqual({}, self.statuses())
        self.assertEqual("NAME\n", self.as_alice("ocre volume ls"))
        self.as_alice(f"ocre pull {url()} && ocre run -d -n always -v data:/data cli.wasm wait && "
                      "ocre kill always && ocre wait always && ocre rm always && ocre volume rm data")
        self.assertEqual(before, self.list_state())
        # Everything is still there
        self.install(self.package)
        self.run_command(f"systemctl enable --now {self.service}")
        self.wait_for(lambda: self.statuses()["always"] == "RUNNING",
                      "The containers do not start again")
        self.assertStarted()


class Daemon(PackageTest, unittest.TestCase):
    package = "ocre-daemon"
    other = "ocre-daemonless"
    manuals = [*MANUALS, "ocred.8"]
    section = "With the daemon"
    service = "ocred.service"
    directory = "/var/lib/ocre"
    owner = "ocre"

    def check_service(self):
        self.assertEqual("enabled", self.property("UnitFileState"))
        self.assertEqual("active", self.property("ActiveState"))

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
        for command in ("ocre ps", "ocre run cli.wasm", "ocre pull http://localhost/a.wasm", "ocre logs no"):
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
        self.assertIn("cli.wasm\n", self.as_alice("ocre images"))
        self.assertEqual("hello\n", self.as_alice(
            "ocre run --rm cli.wasm out hello > out.txt; cat out.txt"))
        self.assertEqual("one\n", self.as_alice(
            "echo one > in.txt; ocre run --rm cli.wasm cat < in.txt | cat"))
        self.as_alice(
            "ocre run -d -n c -v other:/data cli.wasm out hello wait")
        self.assertEqual("ocre", self.stat(
            "/var/lib/ocre/containers/c/config").split()[1].split(":")[0])
        self.assertEqual("NAME\nother\n", self.as_alice("ocre volume ls"))
        self.as_alice("ocre stop c && ocre wait c")
        self.assertEqual("hello\n", self.as_alice(
            "ocre logs c > log.txt; cat log.txt"))
        self.as_alice("ocre rm c && ocre volume rm other")
        self.as_alice(
            f"ocre pull {url()} other.wasm && ocre image rm other.wasm")

    def check_mounts(self):
        # The home directory is only for Alice
        self.as_alice("mkdir data && echo hello > data/a.txt")
        message = "The user 'ocre' cannot read '/home/alice/data'\n"
        for command in ("create", "run", "run -d"):
            self.fails(
                f"ocre {command} -n c -v /home/alice/data:/data cli.wasm", message, "alice")
        self.assertEqual({}, self.statuses())
        # The service does not hide any directory
        self.as_alice("chmod o+x .")
        self.assertEqual("hello\n", self.as_alice(
            "ocre run --rm -v /home/alice/data:/data cli.wasm read /data/a.txt"))
        self.run_command(
            "for i in /srv/data /opt/data /tmp/data; do install -d -o ocre -g ocre $i; done")
        self.as_alice("ocre run --rm -v /srv/data:/srv -v /opt/data:/opt -v /tmp/data:/tmp cli.wasm "
                      "write /srv/a.txt 1 write /opt/a.txt 2 write /tmp/a.txt 3")
        self.assertEqual("1\n2\n3\nocre\n", self.run_command(
            "cat /srv/data/a.txt /opt/data/a.txt /tmp/data/a.txt; stat -c %U /srv/data/a.txt"))
        # The permission is checked again when it starts
        self.as_alice(
            "ocre create -n c -v /home/alice/data:/data cli.wasm && chmod o-x .")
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

        lines = (
            ROOT / "docs/using/Packages.md").read_text().split("```ini\n")[1].split("```")[0]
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
        before = self.run_command("pgrep -x ocred").split()
        self.run_command(f"kill -KILL {pid}")
        self.wait_for(lambda: self.property("MainPID") not in (
            "0", pid) and self.property("ActiveState") == "active", "The daemon does not start again")
        self.assertStarted(no="EXITED")
        after = self.run_command("pgrep -x ocred").split()
        self.assertEqual(set(before) - {pid},
                         set(after) - {self.property("MainPID")})

    def check_removal(self):
        self.remove()
        self.assertEqual(set(), self.processes())
        # The files still belong to somebody
        self.assertEqual("700 ocre:ocre", self.stat("/var/lib/ocre"))
        self.assertEqual("", self.run_command(
            "ls -d /run/ocre 2> /dev/null || true"))


class Daemonless(PackageTest, unittest.TestCase):
    package = "ocre-daemonless"
    other = "ocre-daemon"
    manuals = MANUALS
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
            self.run_command(f"ocre pull {url()} && ocre run -d -n {user} --restart always cli.wasm out hello wait",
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

        # A container that fails to start does not stop the others
        directory = f"{self.directory}/containers/broken"
        self.as_alice("ocre run -d -n broken --restart always cli.wasm wait && ocre shutdown && "
                      f"mkdir {directory}/ctl")
        self.run_command(f"systemctl restart {self.service}")
        self.assertIn("Failed to start the supervisor of container 'broken'\n", self.run_command(
            f"journalctl --no-pager -o cat -u {self.service}"))
        self.assertEqual("STOPPED", self.statuses()["broken"])
        self.as_alice("ocre rm broken")
        self.assertStarted(no="EXITED")

    def check_removal(self):
        # Without the service, the containers belong only to the user
        self.run_command("ocre start bob", user="bob")
        self.remove()
        self.assertEqual({"bob"}, self.processes())
        self.run_command("pkill -u bob -x ocre")
        self.wait_for(lambda: not self.processes(),
                      "The container does not stop")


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
