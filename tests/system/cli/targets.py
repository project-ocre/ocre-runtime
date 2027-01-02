# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""What is tested, and how each one is different from the others."""

import contextlib
import glob
import os
import pathlib
import pwd
import re
import secrets
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time

import certificates
from terminal import (ConsoleTerminal, LinuxTerminal, NuttxConsoleTerminal, NuttxSerialTerminal, NuttxSshTerminal,
                      SerialTerminal, ZephyrSshTerminal)


# Our firmware for Zephyr keeps 256 characters of a serial port, and the one for NuttX more. What arrives after them is
# lost, because nothing tells the other side to wait.
SERIAL_PORT_SIZE = 240

# The first and the last address for the driver mmio: the default of a firmware, and what the configurations of the test
# allow in the simulators
ALL_ADDRESSES = (0, 0xffffffff)
ADDRESSES_OF_SIMULATOR = (0x40000000, 0x5fffffff)


class Target:
    #: The examples of the virtual files that can run on it. Check tests/system/docs/examples.py.
    examples = ()

    #: Its name in skips.py
    system = None

    #: The number of this process, if several ones have a part of the tests each: test_cli.py --jobs
    part = 0

    # The differences between the targets. If the behavior changes, or if one of them is not here, a test fails. If
    # tests are skipped because of it, skips.py has the reason.

    #: What "ocre version" shows
    mode = None

    #: Which parts of docs/using/cli are for it: one of the names in docs/guards.py
    reader = None

    #: The environment variable for what the first option does
    variable = None

    #: What the test types after "ocre" in each command
    options = ""

    #: There are the options -H, for the socket of the daemon, and -w, for the working directory
    has_socket_option = False
    has_workdir_option = False

    #: A part of what "ocre -v run" shows. A firmware has nothing more to tell.
    verbose_message = ""

    #: The test can tell everything to end, as when the system shuts down, and start it again: shut_down()
    has_shutdown = True

    #: A container that never waits does not stop everything else
    has_preemption = True

    #: The test can send a signal to the daemon, to the supervisor of a container and to its process
    can_signal_processes = True

    #: The test can change the files of the working directory, and the directories of the mounts, behind Ocre
    can_change_files = True

    #: used_memory() works
    has_used_memory = False

    #: The test can use all the space that there is for containers and images
    can_fill_storage = False

    #: The shell of the first terminal can start a command and go on, with "&"
    has_background_commands = True

    #: Ocre looks at these files each time that a container starts. Without this, only when the device starts.
    reads_files_again = True

    #: A terminal that stops to take the output only stops the command there
    has_separate_terminals = True

    #: The log of a container is large, and it also has what the runtime engine tells about an error
    has_engine_messages_in_log = True

    #: There are commands to start and stop all the containers together with the system
    has_service_commands = False

    #: The exit status of a command that Ctrl-C ends
    interrupted_status = 130

    #: How much of the output is kept, in bytes
    log_size = 1024 * 1024

    #: The input and output of a command can be files or other programs
    has_redirection = True

    #: How much can be typed at once in the console before the answer. None if the system tells when it has to wait.
    console_size = None

    #: It can download images. Otherwise, cli is already there.
    has_network = True

    #: A command shows what the user types until Enter. The terminals of Linux could too, but the tests do not want it.
    has_echo = True

    #: "ocre load" can use a proxy. The test sets its URL before start().
    has_proxy = True
    proxy = None

    #: There is the WASI SDK, to compile programs. In CI, it must not be missing.
    has_wasi_sdk = "CI" in os.environ or os.path.exists("/opt/wasi-sdk")

    #: It can download images with https. "certificates" is then the directory of the authorities that it trusts.
    has_https = True
    certificates = None

    #: What it tells about another kind of address
    only_http = "Only http and https are supported"

    #: It knows the date, so it notices that a certificate has expired
    has_date = True

    #: It can also download from a server that only has TLS 1.2
    has_old_tls = True

    #: It knows if the server has closed a connection with TLS, and not somebody else
    has_clean_end = False

    #: The firmware has the options for the tests: more commands on NuttX, and others on Zephyr. The one that we publish
    #: does not have them.
    has_test_options = True

    #: Containers can have memory in common. Without it, they are refused.
    has_shared_memory = True
    has_no_shared_memory = False

    #: The firmware has the command take_connections, and a fixed number of connections
    can_take_connections = False

    #: It trusts the authorities of a release, and has a network. The test uses a server in the internet for this.
    has_public_server = False

    #: The same, and the test does not use a proxy, so the system itself connects to them
    has_several_public_servers = False

    #: Its random numbers come from a device of QEMU, which can be missing: start_without_random()
    has_random_device = False

    #: "localhost" is the computer of the test
    has_localhost = True

    #: It can find the address of "localhost"
    knows_localhost = True

    #: It has enough memory for the URL of a redirection with any length
    has_long_urls = True

    #: A case has failed, so the logs can help
    failed = False

    #: It is possible to use two terminals at the same time
    has_two_terminals = True

    #: A command such as "ocre run" kills its container if its terminal is gone, and somebody else can look at it
    has_kill_without_terminal = False

    #: The test can end it at any moment
    can_crash = True

    #: After this, the log and the exit code of a container are still there
    keeps_results = True

    #: After a crash, how many seconds the user has until the containers start. None if there is no such time.
    start_delay = None

    #: The file with everything that was written to the flash. None if there is none.
    flash_file = None

    #: The system has users, with permissions for each directory
    has_users = True

    #: Writes the keys that leave "ocre attach"
    leave_command = r"printf '\030d\n'"

    #: The first terminal of a device
    console = None

    #: Where the containers find the servers of the test
    server = "127.0.0.1"

    #: Where the test finds the servers in the containers
    address = "127.0.0.1"

    #: The test sees the same address of a client as the container
    knows_clients = True

    #: name_server() works
    can_change_name_server = False

    #: The virtual files for the network do not have the option "interface"
    has_no_interfaces = False

    #: The network interface between the test and the containers, if the test knows its name
    interface = None

    #: Another one, which does not lead to the test
    other_interface = None

    #: It has random numbers that are good enough for keys
    has_secure_random = True

    #: A GPIO port, the number of a pin that can be used as an output, and the name of this pin
    gpio_port = None
    gpio_pin = 0
    gpio_name = "led0"

    #: The name that the board gives to a LED
    led = None

    #: The button "sw0" is connected to this LED
    has_connected_button = False

    #: That pin can also be an input, with a resistor and interrupts
    has_gpio_inputs = False

    #: What a read of that pin returns with these options, if nothing is connected to it
    pulled_levels = {"pull=down": 0}

    #: The test can change the level of the button, which has this name: change_pin(). It is also pin 1 of the port.
    can_change_pins = False
    button = None

    #: Pins that a test can use, and how: the options which say what it is, and the ones that are possible with them
    pins = {}

    #: After a restart, the test is there before the containers start again. It has start_delay seconds for this.
    is_faster_than_start = True

    #: The driver mmio, with addresses that a container can use
    has_mmio = False

    #: The firmware has this driver, but no address is allowed
    has_mmio_without_addresses = False

    #: Registers that a test can use: 0x24 bytes from this address. It never reads or writes them. On the board mps2, they
    #: are the LEDs, the buttons and the counters.
    registers = 0x50302000

    #: The first and the last address that the firmware allows. None: the system decides.
    mmio_range = None

    #: The console has what the firmware wrote when it started, and nobody has created a file with keys
    has_start_messages = False

    #: Where the commands go, if this is a TCP address, as the option -H of "ocre"
    remote_address = None

    #: The key for this, as the daemon has it: the name and the hexadecimal digits
    remote_key = None

    #: How many clients can be connected there
    remote_places = 0

    #: The test can stop all the packets of remote_address: cut_network()
    can_cut_network = False

    def cut_network(self):
        """In the context that this returns, nobody gets an answer from the other side, as if somebody had pulled the cable"""
        raise NotImplementedError

    #: The device can leave the network: leave_network()
    can_leave_network = False

    def leave_network(self):
        """In the context that this returns, the device has no network"""
        raise NotImplementedError

    def run_without_network(self, terminal, command):
        """Run a command where the containers are, when remote_address is set"""
        raise NotImplementedError

    #: There can be containers in another working directory at the same time
    has_other_context = False

    #: The containers can use the devices of this computer
    has_linux_devices = False

    #: ocred is a program that the user can start and stop in the shell
    is_nuttx = False

    def before_test(self):
        """Called before each case"""

    def write_configuration(self, name, *lines):
        """Write a file where the one with the settings of the registries is. Its name can have one directory. Returns
        its path for the target."""
        raise NotImplementedError

    def remove_configuration(self, name):
        """Remove a file that write_configuration() has written"""
        raise NotImplementedError

    @property
    def can_require_signatures(self):
        """The test can choose that only signed images are accepted"""
        return self.has_test_options

    @contextlib.contextmanager
    def only_signed_images(self, before):
        """Only accept signed images. Gives the command to use, instead of "ocre". "before" is a command that is executed
        when all of them are still accepted, such as "create ..."."""
        output, success = self.console.run(f"ocre {before}", timeout=60)
        assert success, output

        # This is a command that only the firmware of the test has
        def choose(argument):
            output, success = self.console.run(f"only_signed {argument}")
            assert success, output

        choose("on")
        try:
            yield "ocre"
        finally:
            choose("off")

    def use_proxy(self):
        """Called before a test needs the proxy, if this was not possible at the start"""

    def forget_proxy(self):
        """Called after such a test. The next ones, or the next run on a board, have other servers."""

    def start(self):
        """Start it, with no images and no containers"""

    def stop(self):
        """End it, together with all the terminals. Also after a start() that has failed."""

    def open_terminal(self):
        """Open another terminal"""
        raise NotImplementedError

    def crash(self, first, second):
        """End everything at the same time, and start again. Returns the new terminals."""
        raise NotImplementedError

    def shut_down(self, first, second):
        """The same, but the system tells everything to end, and waits for it"""
        raise NotImplementedError

    def make_directory(self, terminal, name):
        """Create a new directory for the mounts. Returns its absolute path."""
        raise NotImplementedError

    def choose_port(self):
        """Returns a port for a server in a container, with TCP or UDP"""
        # The system never chooses one of these for another program, so it is still free when the container opens it
        for _ in range(1000):
            port = 20000 + secrets.randbelow(12768)
            with socket.socket() as tcp, socket.socket(type=socket.SOCK_DGRAM) as udp:
                try:
                    tcp.bind(("", port))
                    udp.bind(("", port))
                except OSError:
                    continue
                return port
        raise AssertionError("There is no free port")

    @contextlib.contextmanager
    def new_client(self, terminal):
        """The command that starts here in the terminal waits for a container. Returns when it does. There can only be one
        container."""
        yield
        # Nothing in a firmware shows it
        terminal.wait(2)

    def group(self, terminal, *commands):
        """Several commands, to be used like one of them, for example in a pipe"""
        return f"({'; '.join(commands)})"

    @property
    def data(self):
        """The working directory of Ocre"""
        raise NotImplementedError

    def used_memory(self):
        """In all the heaps of the device"""
        raise NotImplementedError

    def name_server(self, port):
        """In the context that this returns, the system asks this port of the test for the addresses of names"""
        raise NotImplementedError

    @property
    def has_pull_down(self):
        return self.has_gpio_inputs and any("pull=down" in options for options in self.pulled_levels)

    def move(self, source, destination):
        """A file or a directory, behind Ocre"""
        raise NotImplementedError

    def write_file(self, path, *lines):
        """A file with this path, behind Ocre"""
        raise NotImplementedError

    def delete_file(self, path):
        """Behind Ocre"""
        raise NotImplementedError

    def create_directory(self, name):
        """As make_directory(), but it is still there after a restart"""
        raise NotImplementedError

    def delete_directory(self, path):
        """An empty one, behind Ocre"""
        raise NotImplementedError

    def file_size(self, terminal, name):
        """The size of a file in the directory of the terminals"""
        raise NotImplementedError

    def reopen_terminal(self, terminal):
        """Close it without warning, and open a new one"""
        terminal.close()
        return self.open_terminal()


def address_of_part(part):
    """One of the loopback. On Linux, all of 127.0.0.0/8 is this computer."""
    high, low = divmod(1 + part, 256)
    return f"127.0.{high}.{low}"


def make_directory_of_part(build_dir, part):
    """Where a simulator runs. It has the flash and the known hosts, so two of them cannot share it."""
    if not part:
        return build_dir
    directory = os.path.join(build_dir, "parts", str(part))
    os.makedirs(directory, exist_ok=True)
    return directory


def other_interface():
    """One of this computer that is not the loopback. None if there is no other one."""
    return next((name for _, name in socket.if_nameindex() if name != "lo"), None)


# Only gpio_sim.sh creates this. The test never looks for other pins, because they can be connected to something.
SIMULATED_PINS = "/sys/kernel/config/gpio-sim/ocre-test"


class Linux(Target):
    examples = ("linux",)
    interface = "lo"
    other_interface = other_interface()
    has_other_context = True
    has_linux_devices = True
    has_echo = False
    directory = None

    #: Where each process writes what its sanitizer has found. None if whoever has started the test looks for it.
    reports = None

    def __init__(self, ocre):
        self.ocre = os.path.abspath(ocre)
        if not self.has_linux_devices:
            return
        if os.path.exists(SIMULATED_PINS):
            if self.part:
                raise SystemExit(
                    "All the parts would use the same simulated pins. Do not use --jobs or --part with gpio_sim.sh.")
            self.use_simulated_pins()
        # For a virtual machine: nobody can know which registers of a computer are free
        address = os.environ.get("OCRE_TEST_REGISTERS")
        if address:
            self.registers = int(address, 0)
            self.has_mmio = True

    def use_simulated_pins(self):
        self.examples = ("linux", "linux-gpio")
        self.gpio_port = "ocre-test"
        self.led = self.gpio_name = "ocre-led0"
        self.has_gpio_inputs = True
        self.can_change_pins = True
        self.button = "ocre-sw0"
        uses = ("", ",out", ",edge=both")
        self.pins = {f"port={self.gpio_port},pin=0": uses,
                     f"name={self.led}": uses}

    def change_pin(self, level):
        """As if somebody outside of the computer pressed the button, or released it"""
        chip = pathlib.Path(SIMULATED_PINS)
        device = (chip / "dev_name").read_text(encoding="utf-8").strip()
        name = (chip / "bank0/chip_name").read_text(encoding="utf-8").strip()
        pull = pathlib.Path("/sys/devices/platform",
                            device, name, "sim_gpio1/pull")
        pull.write_text("pull-up" if level else "pull-down", encoding="utf-8")

    def start(self):
        self.directory = tempfile.mkdtemp(prefix="ocre-cli-")
        self.workdir = os.path.join(self.directory, "work")
        os.mkdir(self.workdir)
        self.collect_reports()
        # Everything that starts from now on has this, also the daemon. So it does not matter who downloads the images.
        os.environ.update(http_proxy=self.proxy,
                          https_proxy=self.proxy, no_proxy=self.server)

        self.certificates = os.path.join(self.directory, "certificates")
        certificates.create_authorities(self.certificates)
        # The terminals and the daemon get this too
        bundle = os.path.join(self.directory, "certificates.pem")
        with open(bundle, "wb") as output:
            for path in glob.glob(os.path.join(self.certificates, "*", "ca.pem")):
                with open(path, "rb") as f:
                    output.write(f.read())
        os.environ["SSL_CERT_FILE"] = bundle

    def collect_reports(self):
        """Nobody looks at the exit status of a supervisor or of the process of a container, and what they write can be in
        the log of a container, which is removed. So each one writes the reports of its sanitizer to a file."""
        variables = ("ASAN_OPTIONS", "TSAN_OPTIONS")
        if all("log_path=" in os.environ.get(name, "") for name in variables):
            # Check tests/run_test.sh
            return
        self.reports = tempfile.mkdtemp(prefix="ocre-cli-reports-")
        # Another user can also have processes
        os.chmod(self.reports, 0o1777)
        for name in variables:
            os.environ[name] = ":".join(
                filter(None, (os.environ.get(name), f"log_path={self.reports}/report")))

    def check_reports(self):
        """The leaks are only found when a process ends"""
        deadline = time.monotonic() + 60
        while self.processes() and time.monotonic() < deadline:
            time.sleep(0.05)
        left = self.processes()
        texts = [path.read_text(encoding="utf-8", errors="replace")
                 for path in sorted(pathlib.Path(self.reports).iterdir())]
        # Two warnings are not errors. Check tests/run_test.sh.
        texts = [text for text in texts if any(
            not re.search(r"Running thread .* was not suspended\. False leaks are possible\.$|"
                          "Unable to get registers from thread", line) for line in text.splitlines())]
        shutil.rmtree(self.reports)
        self.reports = None
        if left:
            raise AssertionError(f"These processes did not end: {left}")
        if texts:
            raise AssertionError(
                "The sanitizers have found errors:\n" + "\n".join(texts))

    def remove_directory(self):
        if not self.directory:
            return
        with contextlib.suppress(FileNotFoundError):
            # The memory of the containers with the capability ocre:shared_heap. Nobody removes it before a restart.
            path = os.path.join(self.workdir, "shared-heap")
            directory = os.stat(self.workdir)
            with open(path, encoding="utf-8") as f:
                number = f.read()
            os.unlink(
                f"/dev/shm/ocre-shared-heap-{number}-{directory.st_dev:x}-{directory.st_ino:x}")
        shutil.rmtree(self.directory)
        self.directory = None

    def stop(self):
        try:
            if self.reports:
                self.check_reports()
        finally:
            self.remove_directory()

    def write_configuration(self, name, *lines):
        # A build that is not for a package uses the directory where the program was started
        path = os.path.join(self.directory, "src/ocre/etc/ocre", name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        self.write_file(path, *lines)
        return path

    def remove_configuration(self, name):
        os.remove(os.path.join(self.directory, "src/ocre/etc/ocre", name))

    def write_command(self):
        """Create "ocre", so that the commands are the same everywhere. Returns its directory."""
        # This is not a function, because in a pipeline that would be one more shell. Ctrl-C ends it immediately, and then
        # nobody waits until ocre has ended.
        programs = os.path.join(self.directory, "bin")
        os.makedirs(programs, exist_ok=True)
        path = os.path.join(programs, "ocre")
        with open(path, "w", encoding="utf-8") as f:
            f.write(f'#!/bin/sh\nexec {self.ocre} {self.options} "$@"\n')
        os.chmod(path, 0o755)
        return programs

    def open_terminal(self):
        return LinuxTerminal(f"export PATH={self.write_command()}:$PATH", self.directory)

    def make_directory(self, terminal, name):
        path = os.path.join(self.directory, name)
        os.makedirs(path, exist_ok=True)
        return path

    @property
    def data(self):
        return self.workdir

    def move(self, source, destination):
        os.rename(source, destination)

    def write_file(self, path, *lines):
        with open(path, "w", encoding="utf-8") as f:
            f.write("".join(f"{line}\n" for line in lines))

    def delete_file(self, path):
        os.remove(path)

    def create_directory(self, name):
        return self.make_directory(None, name)

    def delete_directory(self, path):
        os.rmdir(path)

    @contextlib.contextmanager
    def limited_user(self):
        """A user who is not allowed to read everything. Returns the name, and how to run ocre as this user."""
        # The tests in containers run as root, who can read everything
        user = pwd.getpwnam("nobody") if os.geteuid() == 0 else pwd.getpwuid(
            os.geteuid())
        prefix = []
        if os.geteuid() == 0:
            prefix = ["setpriv", f"--reuid={user.pw_uid}",
                      f"--regid={user.pw_gid}", "--clear-groups"]
            if os.environ.get("OCRE_TEST_COVERAGE"):
                # This user cannot write the data of the coverage where the others are, so it gets its own place. Check
                # tests/coverage/report.sh.
                data = os.path.abspath("other-user.coverage")
                os.makedirs(data, exist_ok=True)
                os.chmod(data, 0o777)
                prefix += ["env", f"GCOV_PREFIX={data}"]
        # To be able to enter the directories of the mounts, which are in this one
        os.chmod(self.directory, 0o711)
        with tempfile.TemporaryDirectory(prefix="ocre-cli-user-") as directory:
            os.chown(directory, user.pw_uid, user.pw_gid)
            os.chmod(directory, 0o755)
            with self.run_as(prefix, directory) as command:
                yield user.pw_name, " ".join([*prefix, command])

    def run_as(self, prefix, directory, *options):
        """What limited_user() needs for this program. Returns the command, without the prefix. The options are for the
        program that has the containers."""
        raise NotImplementedError

    def file_size(self, terminal, name):
        return os.path.getsize(os.path.join(self.directory, name))

    @contextlib.contextmanager
    def other_context(self, *options, before=None):
        """Another working directory with the same images. Gives the command to use it, instead of "ocre". "before" is a
        command that is executed there without the options."""
        with tempfile.TemporaryDirectory(prefix="ocre-cli-other-") as directory:
            shutil.copytree(os.path.join(self.workdir, "images"),
                            os.path.join(directory, "work/images"))
            if before:
                with self.run_as([], directory) as command:
                    subprocess.run(f"{command} {before}", shell=True, cwd=self.directory, stdin=subprocess.DEVNULL,
                                   stdout=subprocess.DEVNULL, check=True)
            with self.run_as([], directory, *options) as command:
                yield command

    def only_signed_images(self, before):
        return self.other_context("--only-signed-images", before=before)

    def processes(self):
        """All the ones of Ocre, with their parents"""
        parents, ours = {}, set()
        for path in glob.glob("/proc/[0-9]*"):
            process = int(os.path.basename(path))
            try:
                with open(f"{path}/status", encoding="utf-8") as f:
                    parents[process] = int(
                        f.read().split("\nPPid:")[1].split()[0])
                with open(f"{path}/cmdline", "rb") as f:
                    if self.directory.encode() in f.read():
                        ours.add(process)
                # A supervisor has another name, but it has opened the directory of its container. This program can
                # have something open there too.
                with open(f"{path}/comm", encoding="utf-8") as f:
                    name = f.read().strip()
                if name.startswith("ocre") and any(self.directory in os.readlink(link) for link in glob.glob(f"{path}/fd/*")):
                    ours.add(process)
            except (FileNotFoundError, ProcessLookupError, PermissionError):
                pass
        # A container has nothing of this itself
        while children := {process for process, parent in parents.items() if parent in ours} - ours:
            ours |= children
        return {process: parent for process, parent in parents.items() if process in ours}

    def daemons(self):
        """The processes that are not for only one container"""
        return set()

    def supervisors(self):
        """The parents of the processes that run the containers, so of the ones without children"""
        def has_session(process):
            # The one of a client can also have a child, but not its own session. It can end while we look.
            with contextlib.suppress(ProcessLookupError):
                return os.getsid(process) == process
            return False

        parents = self.processes()
        return {parent for process, parent in parents.items()
                if parent in parents and process not in parents.values() and has_session(parent)} - self.daemons()

    def container_processes(self):
        """The children of the supervisors. A command that waits for its container is not one of them."""
        supervisors = self.supervisors()
        return {process for process, parent in self.processes().items() if parent in supervisors}

    def send_signal(self, number, processes):
        for process in processes:
            try:
                os.kill(process, number)
            except ProcessLookupError:
                pass

    @contextlib.contextmanager
    def new_client(self, terminal):
        def count_files():
            return len(os.listdir(f"/proc/{supervisor}/fd"))

        def is_asleep(process):
            with contextlib.suppress(FileNotFoundError, ProcessLookupError):
                stat = pathlib.Path(f"/proc/{process}/stat").read_text(
                    encoding="utf-8")
                return stat.rpartition(")")[2].split()[0] == "S"
            return False

        def wait_until(condition):
            deadline = time.monotonic() + 20
            while not condition():
                if time.monotonic() > deadline:
                    raise AssertionError(
                        f"The client does not wait: {terminal.screen!r}")
                time.sleep(0.01)

        supervisor, = self.supervisors()
        # It can still have the connection of the last command
        wait_until(lambda: is_asleep(supervisor))
        before = count_files()
        yield
        # The supervisor has a connection of the client, or the ends of its pipes. If the client sleeps then, it has sent
        # its request. If the supervisor sleeps after this, it has the request, and there is nothing left to do.
        wait_until(lambda: count_files() > before and all(
            map(is_asleep, (*(self.processes().keys() - {supervisor}), supervisor))))

    def kill_everything(self):
        for _ in range(3):
            self.send_signal(signal.SIGKILL, self.processes())

    def stop_everything(self):
        self.send_signal(signal.SIGTERM, self.processes())
        deadline = time.monotonic() + 20
        while self.processes():
            if time.monotonic() > deadline:
                raise AssertionError("There are still processes")
            time.sleep(0.05)

    def crash(self, first, second):
        self.kill_everything()
        # "ocre attach" could not restore the terminal
        for terminal in (first, second):
            terminal.type("stty sane -echo\n")
        self.boot(first)
        first.synchronize()
        second.synchronize()
        return first, second

    def shut_down(self, first, second):
        self.stop_everything()
        self.boot(first)
        first.synchronize()
        second.synchronize()
        return first, second

    def boot(self, terminal):
        """What the service does when the system starts"""
        raise NotImplementedError


class Daemonless(Linux):
    system = "daemonless"
    mode = "daemonless"
    reader = "daemonless"
    variable = "OCRE_WORKDIR"
    verbose_message = "\n<inf> "
    has_workdir_option = True
    has_service_commands = True

    def start(self):
        super().start()
        self.options = f"-w {self.workdir}"

    @contextlib.contextmanager
    def run_as(self, prefix, directory, *options):
        yield " ".join([self.ocre, "-w", f"{directory}/work", *options])

    def boot(self, terminal):
        terminal.synchronize()
        output, success = terminal.run("ocre boot")
        assert success, output


class Daemon(Linux):
    system = "daemon"
    mode = "daemon"
    reader = "daemon"
    variable = "OCRE_SOCKET"
    has_socket_option = True
    verbose_message = ": start (id=c)\nhello\nResponse: ok\n"

    #: Options for the daemon, before the local socket. So if this one is there, the others are too.
    other_addresses = ()

    process = None
    log = None

    def __init__(self, ocre, ocred):
        super().__init__(ocre)
        self.ocred = os.path.abspath(ocred)

    def start(self):
        super().start()
        path = os.path.join(self.directory, "ocre.sock")
        self.options = f"-H {path}"
        self.log = open(os.path.join(self.directory, "log"), "ab")
        self.start_daemon(path)

    def boot(self, terminal):
        self.process.wait()
        self.start_daemon(os.path.join(self.directory, "ocre.sock"))

    def stop_everything(self):
        super().stop_everything()
        self.check_daemon()

    def read_log(self):
        with open(self.log.name, encoding="utf-8", errors="replace") as f:
            return f.read()

    def check_daemon(self):
        """The daemon was told to end. Check collect_reports() for what a sanitizer finds."""
        status = self.process.wait(20)
        if status:
            raise AssertionError(
                f"ocred ended with status {status}. Its log:\n{self.read_log()}")

    def daemons(self):
        # Each client also has a process, and this one has a child if the client is in the network. The sanitizer for
        # leaks also creates one when it ends. The processes of a container are different: they have their own session.
        processes = {self.process.pid}
        for process, parent in self.processes().items():
            with contextlib.suppress(ProcessLookupError):
                if parent == self.process.pid and os.getsid(process) != process:
                    processes.add(process)
        return processes

    @contextlib.contextmanager
    def run_as(self, prefix, directory, *options):
        path = f"{directory}/ocre.sock"
        with subprocess.Popen([*prefix, self.ocred, "-w", f"{directory}/work", "-H", path, *options],
                              cwd=self.directory, stdin=subprocess.DEVNULL, stdout=self.log, stderr=self.log) as process:
            try:
                self.wait_for_daemon(process, path)
                yield f"{self.ocre} -H {path}"
            finally:
                process.terminate()

    def start_daemon(self, path):
        self.process = subprocess.Popen(
            [self.ocred, "-w", self.workdir, *self.other_addresses, "-H", path,
                "-P", os.path.join(self.directory, "pid")],
            cwd=self.directory, stdin=subprocess.DEVNULL, stdout=self.log, stderr=self.log)
        self.wait_for_daemon(self.process, path)

    def wait_for_daemon(self, process, path):
        deadline = time.monotonic() + 10
        while not self.is_ready(path):
            if process.poll() is not None or time.monotonic() > deadline:
                raise AssertionError("The daemon does not start")
            time.sleep(0.05)

    @staticmethod
    def is_ready(path):
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
            return s.connect_ex(path) == 0

    def stop(self):
        try:
            if self.failed and self.log:
                # Before the check, which can fail too
                print(
                    f"\nThe log of ocred:\n{self.read_log()}", file=sys.stderr)
            if self.process:
                self.process.terminate()
                self.check_daemon()
        finally:
            if self.log:
                self.log.close()
            super().stop()


def can_use_firewall():
    """This needs iptables, and in a container the permission NET_ADMIN"""
    return bool(shutil.which("iptables")) and not subprocess.run(
        ["iptables", "-w", "-S"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False).returncode


class DaemonTcp(Daemon):
    """The commands go to a TCP address. The daemon also has the local socket."""
    system = "daemon-tcp"
    remote_places = 64

    def __init__(self, ocre, ocred):
        super().__init__(ocre, ocred)
        self.remote_address = f"tcp://127.0.0.1:{self.choose_port()}"
        self.can_cut_network = can_use_firewall()

    @contextlib.contextmanager
    def cut_network(self):
        port = self.remote_address.rsplit(":", 1)[1]
        rules = [["INPUT", "-p", "tcp", option, port, "-j", "DROP"]
                 for option in ("--dport", "--sport")]
        for rule in rules:
            subprocess.run(["iptables", "-w", "-I", *rule], check=True)
        try:
            yield
        finally:
            for rule in rules:
                subprocess.run(["iptables", "-w", "-D", *rule], check=True)

    def protect(self):
        """What the daemon and the client need besides the address"""
        return ("--allow-tcp-without-key",), ""

    def start(self):
        options, client_options = self.protect()
        self.other_addresses = ("-H", self.remote_address, *options)
        super().start()
        self.options = f"-H {self.remote_address} {client_options}"

    def run_without_network(self, terminal, command):
        return terminal.run(command.replace("ocre", f"{self.ocre} -H {self.directory}/ocre.sock", 1))


def write_key_file(path, *keys):
    """Create a file with these keys, that only we can read. Returns its path."""
    with open(path, "w", encoding="utf-8", opener=lambda path, flags: os.open(path, flags, 0o600)) as f:
        f.writelines(f"{name}:{key}\n" for name, key in keys)
    return path


class DaemonKey(DaemonTcp):
    """The same, with encryption"""
    system = "daemon-key"
    keys = None

    def __init__(self, ocre, ocred):
        super().__init__(ocre, ocred)
        self.remote_key = ("test", secrets.token_hex(32))

    def protect(self):
        # The directory of the other files does not exist yet
        self.keys = tempfile.mkdtemp(prefix="ocre-cli-keys-")
        self.write_device_keys(
            ("other", secrets.token_hex(32)), self.remote_key)
        return ("-K", os.path.join(self.keys, "device")), f"-K {self.write_key('client', self.remote_key)}"

    def write_key(self, file, *keys):
        """Create a file for a client. Returns its path."""
        return write_key_file(os.path.join(self.keys, file), *keys)

    def write_device_keys(self, *keys):
        """Change which keys the daemon accepts"""
        self.write_key("device", *keys)

    def check_daemon(self):
        super().check_daemon()
        if self.remote_key[1] in self.read_log():
            raise AssertionError("The key is in the log")

    def stop(self):
        try:
            super().stop()
        finally:
            if self.keys:
                shutil.rmtree(self.keys)


class OciImage(Daemon):
    """The daemon is in the OCI image, and the command line is in this computer. It is used as
    docs/using/OciImage.md says."""

    system = "oci"
    can_signal_processes = False
    can_change_files = False
    has_engine_messages_in_log = False
    has_users = False
    has_other_context = False
    can_require_signatures = False
    has_linux_devices = False
    examples = ()
    interface = None
    other_interface = None
    # The computers of CI that build the image do not have it
    has_wasi_sdk = os.path.exists("/opt/wasi-sdk")
    # There, this is the OCI container, and not this computer
    has_localhost = False
    knows_clients = False

    name = "ocre-img-test-end-to-end"
    documentation = pathlib.Path(
        __file__).resolve().parents[3] / "docs/using/OciImage.md"

    def __init__(self, ocre, image):
        super().__init__(ocre, "ocred")
        self.image = image
        self.engine = os.environ.get("CONTAINER_ENGINE") or (
            "docker" if shutil.which("docker") else "podman")
        # The package podman-docker has a "docker" that is Podman
        self.is_podman = "podman" in self.run_engine("--version").lower()
        # It can be there from the last time
        self.run_engine("rm", "-f", "-v", self.name, check=False)
        # The containers of Ocre need the address, and not the name
        self.server = self.find_server()
        # The OCI container only publishes this one
        self.port = super().choose_port()

    def run_engine(self, *arguments, check=True):
        """Returns the output. The warnings of the engine are not in it."""
        result = subprocess.run([self.engine, *arguments], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE, text=True)
        if check and result.returncode:
            raise AssertionError(
                f"{self.engine} {' '.join(arguments)}: {result.stdout}{result.stderr}")
        return result.stdout

    def read_engine_log(self):
        """What ocred has written, to both streams"""
        return subprocess.run([self.engine, "logs", self.name], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, text=True, check=False).stdout

    def find_server(self):
        output = self.run_engine("run", "--rm", "--name", self.name, "--add-host",
                                 "host.docker.internal:host-gateway", self.image,
                                 "getent", "ahostsv4", "host.docker.internal")
        try:
            address = output.split()[0]
            socket.inet_aton(address)
        except (IndexError, OSError) as e:
            raise AssertionError(
                f"This is not the address of this computer: {output!r}") from e
        return address

    # The processes are in the OCI container
    new_client = Target.new_client

    def command(self):
        """The command of the documentation, with the names of the test, and what only the test needs"""
        text = self.documentation.read_text(encoding="utf-8")
        section = text.split(
            "\n## Use it from the host\n")[1].split("\n## ")[0]
        command = section.split("```sh\n")[1].split("```")[0]
        user = '--user "$(id -u):$(id -g)"'
        replacements = {
            "docker run": f"{self.engine} run",
            "--name ocre ": f"--name {self.name} -p {self.address}:{self.port}:{self.port} "
            f"-p {self.address}:{self.port}:{self.port}/udp "
            f"-e http_proxy={self.proxy} -e https_proxy={self.proxy} "
            f"-e no_proxy={self.server} "
            f"-v {self.directory}/certificates.pem:/certificates.pem:ro -e SSL_CERT_FILE=/certificates.pem ",
            "ghcr.io/project-ocre/ocre-runtime/ocre": self.image,
        }
        if self.is_podman and os.geteuid():
            userns = section.split("With Podman without root, use `")[
                1].split("`")[0]
            replacements[user] = userns
        for old, new in replacements.items():
            if command.count(old) != 1:
                raise AssertionError(f"{old!r} is not in the documentation")
            command = command.replace(old, new)
        # The home directory is also where Docker and Podman have their configuration, so do not change it for them
        return command.replace("~/", f"{self.directory}/").replace("$HOME/", f"{self.directory}/")

    def start(self):
        Linux.start(self)
        path = os.path.join(self.directory, "ocre/run/ocre.sock")
        self.options = f"-H {path}"
        result = subprocess.run(["sh", "-e", "-c", self.command()], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True)
        if result.returncode:
            raise AssertionError(result.stdout)
        self.wait_until_ready()

    def wait_until_ready(self):
        deadline = time.monotonic() + 30
        while not self.is_ready(os.path.join(self.directory, "ocre/run/ocre.sock")):
            if time.monotonic() > deadline:
                raise AssertionError(
                    f"The daemon does not start: {self.read_engine_log()}")
            time.sleep(0.05)

    def boot(self, terminal):
        self.run_engine("start", self.name)
        self.wait_until_ready()

    def kill_everything(self):
        self.run_engine("kill", self.name)

    def stop_everything(self):
        # The daemon needs up to 10 seconds
        self.run_engine("stop", "-t", "20", self.name)

    def stop(self):
        if self.failed:
            print(
                f"\nThe log of ocred:\n{self.read_engine_log()}", file=sys.stderr)
        self.run_engine("rm", "-f", "-v", self.name, check=False)
        Linux.stop(self)

    def choose_port(self):
        return self.port

    def write_configuration(self, name, *lines):
        path = f"/etc/ocre/{name}"
        subprocess.run([self.engine, "exec", "-i", "-u", "0", self.name, "sh", "-c",
                        f"mkdir -p {os.path.dirname(path)} && cat > {path}"],
                       input="".join(f"{line}\n" for line in lines), text=True, check=True)
        return path

    def remove_configuration(self, name):
        subprocess.run([self.engine, "exec", "-u", "0", self.name,
                       "rm", f"/etc/ocre/{name}"], check=True)

    def make_directory(self, terminal, name):
        return super().make_directory(terminal, os.path.join("ocre/data", name))


class Zephyr(Target):
    mode = "monolithic"
    reader = "zephyr"
    has_shutdown = False
    can_signal_processes = False
    reads_files_again = False
    has_engine_messages_in_log = False
    has_users = False
    log_size = 4096
    has_redirection = False
    has_date = False
    has_old_tls = False
    has_long_urls = False
    keeps_results = False
    has_kill_without_terminal = True
    password = None
    data = "/lfs/ocre"
    can_fill_storage = True
    has_background_commands = False

    #: Where the SSH server listens. None if this is on all the addresses.
    ssh_address = None

    def start_ssh_server(self):
        """The second terminal is a session of it. The password is new each time."""
        # A board can still have the ones of the last run
        self.console.run("net sshd stop")
        self.console.run("net ssh_key free 0")
        if not self.console.run("net ssh_key load 0 priv test")[1]:
            # The time is random. A board needs minutes for it.
            for command in ("net ssh_key gen 0 rsa 2048", "net ssh_key save 0 priv test"):
                output, success = self.console.run(command, timeout=1800)
                assert success, output
            # The host key is another one now
            with open(self.known_hosts, "wb"):
                pass
        self.password = secrets.token_hex(12)
        output, success = self.console.run(
            f"net sshd start -u test -p {self.password}"
            + (f" -b {self.ssh_address}:{self.ssh_port}" if self.ssh_address else ""))
        assert success, output

    def use_proxy(self):
        for name, value in (("http_proxy", self.proxy), ("https_proxy", self.proxy), ("no_proxy", self.server)):
            output, success = self.console.run(f"posix env set {name}={value}")
            assert success, output

    def forget_proxy(self):
        for name in ("http_proxy", "https_proxy", "no_proxy"):
            self.console.run(f"posix env unset {name}")

    def run_on_device(self, command):
        output, success = self.console.run(command)
        assert success, f"{command}: {output}"

    def used_memory(self):
        output, success = self.console.run("used_memory")
        assert success, output
        return int(output)

    @contextlib.contextmanager
    def name_server(self, port):
        try:
            # It can also fail after it has removed the other one
            self.run_on_device(f"name_server {self.server}:{port}")
            yield
        finally:
            self.run_on_device("name_server")

    def move(self, source, destination):
        self.run_on_device(f"fs mv {source} {destination}")

    def create_directory(self, name):
        # This one is in the flash
        return self.make_directory(self.console, name)

    def delete_directory(self, path):
        self.run_on_device(f"fs rm {path}")

    def write_configuration(self, name, *lines):
        path = f"{self.data}/{name}"
        if "/" in name:
            # It can be there already
            self.console.run(f"fs mkdir {os.path.dirname(path)}")
        self.console.run(f"fs rm {path}")
        self.write_file(path, *lines)
        return path

    def write_file(self, path, *lines):
        data = "".join(f"{line}\n" for line in lines).encode()
        for i in range(0, len(data), 16):
            self.run_on_device(
                f"fs write {path} {data[i:i + 16].hex(' ')}")

    def delete_file(self, path):
        self.run_on_device(f"fs rm {path}")

    def remove_configuration(self, name):
        self.delete_file(f"{self.data}/{name}")

    def log_in(self):
        return ZephyrSshTerminal(
            self.ssh_address or self.address, self.ssh_port, self.known_hosts, "test", self.password)

    def reopen_terminal(self, terminal):
        terminal.close()
        # Zephyr only accepts a connection after the previous one ended, and with it the command that was running there
        time.sleep(3)
        return self.log_in()

    def make_directory(self, terminal, name):
        path = f"/lfs/{name}"
        # It can be there from the last time
        terminal.run(f"fs mkdir {path}")
        return path


def read_zephyr_config(build_dir):
    return pathlib.Path(build_dir, "zephyr", ".config").read_text(encoding="utf-8")


def is_zephyr_in_qemu(build_dir):
    return "CONFIG_NET_QEMU_USER=y\n" in read_zephyr_config(build_dir)


#: What a device writes about it each time that Ocre starts, and if it listens
STATE_OF_REMOTE_CONTROL = rb"emote control[^\n]*\n"
PORT_OF_REMOTE_CONTROL = rb"remote control listens on port (\d+) of [^\n]*\n"


class FilesOfUser:
    """A real board can already have the keys and the settings of somebody. The tests write their own ones to the same files,
    or need that there are none. So these are somewhere else during the test. If it is interrupted, they stay there, and the
    next one puts them back at its end."""

    #: Where the flash is, and the command of the shell that shows the names in a directory
    flash = None
    list_command = None

    def find_files_of_user(self):
        """Where each one is, and where it is during the test"""
        return [(f"{directory}/{name}", f"{self.flash}/saved-{name}") for directory, name in (
            (self.flash, "ocre.key"), (self.data, "trust"), (self.data, "registries"))]

    def list_directory(self, path):
        """Returns the names, or None if it is not a directory"""
        output, success = self.console.run(f"{self.list_command} {path}")
        # Zephyr can also show the sizes, before the names. NuttX shows the name of the directory first, with a colon.
        return [line.split()[-1].rstrip("/") for line in output.splitlines()
                if line.strip() and not line.endswith(":")] if success else None

    def has_file(self, path):
        directory, name = path.rsplit("/", 1)
        return name in (self.list_directory(directory) or ())

    def delete_tree(self, path):
        raise NotImplementedError

    def put_files_aside(self):
        for path, saved in self.find_files_of_user():
            if self.has_file(path):
                if self.has_file(saved):
                    # A test was interrupted, so this one is from there
                    self.delete_tree(path)
                else:
                    self.move(path, saved)

    def put_files_back(self):
        for path, saved in self.find_files_of_user():
            if self.has_file(saved):
                if self.has_file(path):
                    self.delete_tree(path)
                self.move(saved, path)


class Firmware(Zephyr):
    has_secure_random = False

    def __init__(self, build_dir, published):
        self.build_dir = os.path.abspath(build_dir)
        self.directory_of_part = make_directory_of_part(
            self.build_dir, self.part)
        config = read_zephyr_config(build_dir)
        self.config = config
        qemu = is_zephyr_in_qemu(build_dir)
        self.has_localhost = not qemu
        # Check build.sh
        self.certificates = os.path.join(
            build_dir, "..", "build.certificates")
        self.known_hosts = os.path.join(self.directory_of_part, "known_hosts")
        # Inside of QEMU, this is the computer
        self.server = "10.0.2.2" if qemu else "127.0.0.1"
        self.is_qemu = qemu
        self.console_size = SERIAL_PORT_SIZE if qemu else None
        # The ports are in the configuration of the firmware, so each part has another address of this computer
        if self.part and qemu:
            self.address = address_of_part(self.part)
        elif self.part:
            self.ssh_address = address_of_part(self.part)
        self.can_change_name_server = qemu and not published
        self.can_take_connections = qemu and not published
        self.has_used_memory = not published
        # Check the options of the board in the sample
        self.ssh_port = 2223 if qemu else int(
            re.search("^CONFIG_SSH_PORT=(.*)", config, re.MULTILINE)[1])
        self.system = "zephyr-qemu" if qemu else "zephyr-sim"
        self.has_no_interfaces = not qemu
        self.interface = "eth0" if qemu else None
        # The one for connections inside of the device
        self.other_interface = "lo" if qemu else None
        self.has_preemption = qemu
        self.has_test_options = not published
        self.has_coverage = "CONFIG_COVERAGE=y\n" in config
        # The firmware for the users only trusts public authorities
        self.has_https = not published
        self.has_public_server = published
        self.knows_clients = not qemu
        self.gpio_port = "gpio_led0" if qemu else "gpio0"
        self.led = "led0"
        self.has_gpio_inputs = not qemu
        # On both, led0 is also the pin 0
        self.pins = {f"port={self.gpio_port},pin=0": (",out",) if qemu else ("", ",out", ",edge=both"),
                     "name=led0": (",out",)}
        # native_sim only has addresses for it in the firmware for the tests
        self.has_mmio = qemu or not published
        self.mmio_range = ALL_ADDRESSES if qemu else ADDRESSES_OF_SIMULATOR
        self.has_mmio_without_addresses = not self.has_mmio
        self.has_shared_memory = "CONFIG_OCRE_SHARED_HEAP=y\n" in config
        self.has_no_shared_memory = not self.has_shared_memory
        self.has_start_messages = True
        self.examples = ("firmware", "qemu") if qemu else ("firmware",)
        self.start_delay = 5
        self.flash_file = os.path.join(self.directory_of_part, "flash.bin")
        # What the last run has left, as for NuttX
        with contextlib.suppress(FileNotFoundError):
            os.remove(self.flash_file)
        if qemu:
            # It is the memory of QEMU, so it needs this size: check CMakeLists.txt of the sample
            with open(self.flash_file, "wb") as f:
                f.write(b"\xff" * 16 * 1024 * 1024)

    def start(self):
        self.console = ConsoleTerminal(
            self.build_dir, self.has_coverage, self.directory_of_part if self.part else None, self.address)
        # Ocre starts at the same time as the shell, and always writes one line about this. It must not be a part of the
        # first answer.
        self.console.wait_for_message(STATE_OF_REMOTE_CONTROL)
        self.console.forget()
        self.console_used = False
        self.start_ssh_server()

    def stop(self):
        if self.console:
            self.console.close()

    def choose_port(self):
        # QEMU only forwards this one. Check the options of the board in the sample.
        return 2324 if self.is_qemu else super().choose_port()

    def crash(self, first, second):
        second.close()
        self.console.close()
        self.start()
        return self.open_terminal(), self.open_terminal()

    def open_terminal(self):
        if not self.console_used:
            self.console_used = True
            return self.console
        return self.log_in()


class Board(FilesOfUser, Zephyr):
    flash = "/lfs"
    list_command = "fs ls"
    console_size = SERIAL_PORT_SIZE
    system = "zephyr-board"
    examples = ("firmware",)
    led = "led0"
    # It has no name
    gpio_name = None
    pins = {"name=led0": (",out",),
            "name=sw0": ("", ",edge=rising", ",edge=both")}
    has_mmio = True
    mmio_range = ALL_ADDRESSES
    ssh_port = 22
    start_delay = 5

    has_localhost = False
    # The test can run in a container, for example in the Devcontainer. The board only sees the address of the computer.
    knows_clients = False

    def __init__(self, serial, address, server, certificates, connect, published):
        self.serial = serial
        self.has_https = certificates is not None
        self.has_test_options = not published
        self.has_shared_memory = not published
        self.has_no_shared_memory = published
        # The boards with a network have a port with this label, where this pin is free
        if address is not None:
            self.gpio_port = "gpio0"
            self.gpio_pin = 4
            self.has_gpio_inputs = True
            self.pulled_levels = {"pull=up": 1, "low,pull=up": 0, "pull=down": 0, "low,pull=down": 1,
                                  "low,pull=up,edge=rising": 0, "pull=up,edge=both": 1}
        self.can_change_name_server = not published and address is not None
        self.can_take_connections = self.can_change_name_server
        self.has_used_memory = not published
        # The firmware for the tests also trusts the authorities of a release, if it has https
        self.has_public_server = address is not None and (
            published or certificates is not None)
        self.has_several_public_servers = self.has_public_server
        self.certificates = certificates
        self.address = address
        self.has_network = address is not None
        self.has_two_terminals = address is not None
        self.server = server
        self.known_hosts_file = tempfile.NamedTemporaryFile()
        self.known_hosts = self.known_hosts_file.name
        # As for NuttxBoard
        self.connect_commands = connect
        self.can_crash = address is None or connect is not None
        self.can_change_files = self.can_crash
        if not self.can_crash:
            self.start_delay = None
        self.has_connection = True

    def start(self):
        self.console_used = False

    def stop(self):
        """The terminals are already closed"""
        if self.console:
            self.console.close()
            self.console = SerialTerminal(self.serial)
            self.put_files_back()
            self.console.close()

    def delete_tree(self, path):
        for name in self.list_directory(path) or ():
            self.delete_tree(f"{path}/{name}")
        self.delete_file(path)

    def connect(self):
        for _ in range(5):
            for command in self.connect_commands:
                try:
                    self.console.run(command, timeout=60)
                except AssertionError:
                    # The message would have the password of the network
                    raise AssertionError(
                        "A command for the network does not end") from None
            # The address comes later
            for _ in range(20):
                self.console.synchronize()
                if f"{self.address}/" in self.console.run("net ipv4")[0]:
                    return
                self.console.wait(1)
            # After a restart, the router can still have the old Wi-Fi connection. Then no address comes with the new
            # one, and connecting again does nothing while there is one.
            self.console.run("wifi disconnect", timeout=60)
            self.console.wait(1)
        raise AssertionError("The board does not get its address")

    def crash(self, first, second):
        """There is no network yet, so this only returns the console. open_terminal() does the rest."""
        # Zephyr does not stop anything before. The console can be busy.
        (second or first).type("kernel reboot\r")
        (second or first).wait(1)
        if second:
            second.close()
        self.console.close()
        self.console = SerialTerminal(self.serial)
        self.has_connection = False
        return self.console, None

    def open_terminal(self):
        if not self.console_used:
            self.console_used = True
            self.console = SerialTerminal(self.serial)
            self.put_files_aside()
            return self.console
        if not self.has_connection:
            self.connect()
            self.has_connection = True
            self.password = None
        if not self.password:
            self.start_ssh_server()
        return self.log_in()


class Nuttx(Target):
    """ocred and the ocre command in NuttX, where the flash is a file of this computer"""
    examples = ("nuttx",)

    mode = "monolithic"
    is_nuttx = True
    reader = "nuttx"
    led = "led0"
    pins = {"name=led0": (",out",),
            "name=sw0": ("", ",edge=rising", ",edge=both")}
    has_connected_button = True
    container_port = 2324
    data = "/data/ocre"
    has_used_memory = True
    can_fill_storage = True
    has_shutdown = False
    can_signal_processes = False
    reads_files_again = False
    has_engine_messages_in_log = False
    has_users = False
    has_date = False
    has_old_tls = False
    has_clean_end = True
    has_localhost = False
    has_long_urls = False
    log_size = 4096
    leave_command = r"printf \\x18 d \\n"
    keeps_results = False
    start_delay = 5
    #: ocred writes its messages to a file, and not to the console where it was started
    has_messages_in_file = False

    def __init__(self, board, build_dir, published):
        self.build_dir = os.path.abspath(build_dir)
        self.directory_of_part = make_directory_of_part(
            self.build_dir, self.part)
        nuttx = os.path.join(self.build_dir, "nuttx", "nuttx")
        self.certificates = os.path.join(self.build_dir, "certificates")
        with open(os.path.join(self.build_dir, "nuttx", ".config"), encoding="utf-8") as f:
            config = f.read()
        self.has_test_options = "CONFIG_OCRE_TEST_COMMANDS=y\n" in config
        # The firmware for the users only trusts public authorities
        self.has_https = not published
        self.has_public_server = published
        # The simulator only has addresses for it in the firmware for the tests
        self.has_mmio = board != "sim" or not published
        self.mmio_range = ADDRESSES_OF_SIMULATOR if board == "sim" else ALL_ADDRESSES
        self.has_mmio_without_addresses = not self.has_mmio
        self.has_shared_memory = "CONFIG_OCRE_SHARED_HEAP=y\n" in config
        self.has_no_shared_memory = not self.has_shared_memory
        self.has_old_tls = "CONFIG_MBEDTLS_SSL_PROTO_TLS1_2=y\n" in config
        self.can_change_name_server = not published
        self.has_coverage = "CONFIG_COVERAGE_ALL=y\n" in config
        self.config = config
        self.is_qemu = board != "sim"
        self.console_size = SERIAL_PORT_SIZE if self.is_qemu else None
        self.has_random_device = self.is_qemu
        self.has_secure_random = self.is_qemu
        self.system = "nuttx-qemu" if self.is_qemu else "nuttx-sim"
        self.has_localhost = self.knows_clients = not self.is_qemu
        if not self.is_qemu:
            # The simulator of NuttX has some pins of its own
            self.gpio_port = "gpio0"
            self.gpio_name = "gpio0"
            self.has_gpio_inputs = True
            self.pulled_levels = {"pull=up": 1, "low,pull=up": 0, "low,pull=down": 1, "low,pull=up,edge=rising": 0,
                                  "pull=up,edge=both": 1, "pull=down": 0}
            self.pins = {**self.pins, "name=gpio1": ("", ",out"),
                         "port=gpio0,pin=0": ("", ",out", ",low,pull=up", ",pull=up,edge=both")}
        # The second terminal is a session of its SSH server. Its key and the user are new each time, and stay after a
        # restart.
        self.ssh_port = super().choose_port()
        self.password = None
        self.known_hosts = os.path.join(self.directory_of_part, "known_hosts")
        with open(self.known_hosts, "wb"):
            pass
        # The simulator looks for it in the current directory
        self.flash_file = os.path.join(self.directory_of_part, "flash.bin")
        with open(self.flash_file, "wb") as f:
            # QEMU needs one with this size. An erased flash only has ones.
            f.write(b"\xff" * (64 if self.is_qemu else 16) * 1024 * 1024)
        if not self.is_qemu:
            self.command = [nuttx]
            # It uses the sockets of the computer, which also has the interfaces
            self.interface = Linux.interface
            self.other_interface = Linux.other_interface
        else:
            self.interface = "eth0"
            self.other_interface = "lo"
            # Inside of QEMU, this is the computer
            self.server = "10.0.2.2"
            if self.part:
                # The port of the containers is always the same
                self.address = address_of_part(self.part)
            forwards = "".join(f",hostfwd={protocol}:{self.address}:{port}-:{port}" for protocol, port in (
                ("tcp", self.container_port), ("udp", self.container_port), ("tcp", self.ssh_port)))
            self.minimal_command = [
                "qemu-system-arm", "-M", "virt,virtualization=off,gic-version=2", "-cpu", "cortex-a7", "-m", "128",
                "-nographic", "-global", "virtio-mmio.force-legacy=false", "-kernel", nuttx]
            self.command = [
                *self.minimal_command,
                "-netdev", f"user,id=net{forwards}",
                "-device", "virtio-net-device,netdev=net,bus=virtio-mmio-bus.0",
                "-device", "virtio-rng-device,bus=virtio-mmio-bus.1",
                "-drive", f"if=pflash,unit=1,format=raw,file={self.flash_file}"]
        self.scripts = 0

    def start(self):
        self.console = NuttxConsoleTerminal(
            self.command, self.directory_of_part, self.has_coverage)
        # As on Zephyr
        self.console.wait_for_message(STATE_OF_REMOTE_CONTROL)
        self.console.forget()
        self.console_used = False
        self.has_messages_in_file = False
        if not self.password:
            self.add_user()
        self.start_ssh_server()

    def start_without_random(self, second):
        """Start one without the source of random numbers, and with an empty flash. Returns its terminal, and what it
        wrote before the shell. This one ends first, and crash() starts it again."""
        second.close()
        self.console.close()
        terminal = NuttxConsoleTerminal([
            *self.minimal_command, "-netdev", "user,id=net",
            "-device", "virtio-net-device,netdev=net,bus=virtio-mmio-bus.0"], self.directory_of_part)
        return terminal, terminal.raw.decode("utf-8", "replace").replace("\r", "")

    def add_user(self):
        self.password = f"aA1-{secrets.token_hex(16)}"
        output, success = self.console.run(f"useradd test {self.password}")
        assert success, output

    def start_ssh_server(self):
        # It writes a message for each connection
        self.console.start_command(
            f"dropbear {self.ssh_port} 2> /tmp/dropbear.txt &")
        self.console.expect("listening on port")
        self.console.synchronize()

    def before_test(self):
        # The system has started ocred, and its messages are in the console. If one comes while the shell writes, both
        # are mixed. Only the options for the tests disable these messages.
        if not self.has_test_options and not self.has_messages_in_file:
            self.stop_daemon()
            self.has_messages_in_file = True
            self.start_daemon()

    def start_daemon(self):
        if not self.has_messages_in_file:
            before = len(re.findall(
                STATE_OF_REMOTE_CONTROL, self.console.raw))
            self.console.start_command("ocred &")
            self.console.expect("Ocre daemon started")
            # This is its last message
            self.console.wait_for_message(STATE_OF_REMOTE_CONTROL, before + 1)
            self.console.synchronize()
            return
        self.console.start_command("ocred 2> /tmp/ocred.txt &")
        self.console.wait(0.5)
        self.console.synchronize()
        deadline = time.monotonic() + 60
        while not self.console.run("ocre ps")[1]:
            if time.monotonic() > deadline:
                raise AssertionError("ocred does not start")
            self.console.wait(0.5)

    def stop_daemon(self, signal=15):
        """Returns when it has ended"""
        self.console.start_command(f"pkill -{signal} ocred")
        if not self.has_messages_in_file and signal == 15:
            try:
                self.console.expect("Ocre daemon stopping", 10)
            except AssertionError:
                # A board was not restarted since another test, which has sent the messages to a file or stopped ocred
                pass
        deadline = time.monotonic() + 60
        while True:
            # The commands that wait for a container also end now, and their output can be in the middle of a command
            self.console.wait(0.5)
            self.console.synchronize()
            if not self.is_daemon_running():
                break
            if time.monotonic() > deadline:
                raise AssertionError("ocred does not end")

    def use_proxy(self):
        # The environment is the one of who starts it
        self.stop_daemon()
        for name, value in (("http_proxy", self.proxy), ("https_proxy", self.proxy), ("no_proxy", self.server)):
            output, success = self.console.run(f"set {name} {value}")
            assert success, output
        self.start_daemon()

    def forget_proxy(self):
        self.stop_daemon()
        for name in ("http_proxy", "https_proxy", "no_proxy"):
            self.console.run(f"unset {name}")
        self.start_daemon()

    def run_on_device(self, command):
        output, success = self.console.run(command)
        assert success, f"{command}: {output}"

    def used_memory(self):
        output, success = self.console.run("free")
        assert success, output
        lines = [line.split() for line in output.splitlines()]
        assert lines[0][1] == "used", output
        return sum(int(line[1]) for line in lines[1:])

    @contextlib.contextmanager
    def name_server(self, port):
        try:
            # It can also fail after it has removed the other one
            self.run_on_device(f"name_server {self.server} {port}")
            yield
        finally:
            self.run_on_device("name_server")

    def move(self, source, destination):
        self.run_on_device(f"mv {source} {destination}")

    def create_directory(self, name):
        # The files in /tmp are only in the memory
        path = f"/data/{name}"
        self.console.run(f"mkdir {path}")
        return path

    def delete_directory(self, path):
        self.run_on_device(f"rmdir {path}")

    def write_configuration(self, name, *lines):
        path = f"{self.data}/{name}"
        if "/" in name:
            # It can be there already
            self.console.run(f"mkdir {os.path.dirname(path)}")
        self.console.run(f"rm {path}")
        self.write_file(path, *lines)
        return path

    def write_file(self, path, *lines):
        for line in lines:
            self.run_on_device(f'echo "{line}" >> {path}')

    def delete_file(self, path):
        self.run_on_device(f"rm {path}")

    def remove_configuration(self, name):
        self.delete_file(f"{self.data}/{name}")

    def is_daemon_running(self):
        return self.console.run("pidof ocred")[1]

    def stop(self):
        if self.console:
            self.console.close()

    def choose_port(self):
        # QEMU only forwards this one
        return self.container_port if self.is_qemu else super().choose_port()

    def crash(self, first, second):
        second.close()
        self.console.close()
        self.start()
        return self.open_terminal(), self.open_terminal()

    def open_terminal(self):
        if not self.console_used:
            self.console_used = True
            return self.console
        return self.log_in("test", self.password)

    def log_in(self, user, password):
        return NuttxSshTerminal(self.address, self.ssh_port, self.known_hosts, user, password)

    def make_directory(self, terminal, name):
        path = f"/tmp/{name}"
        # It can be there from the last time
        terminal.run(f"mkdir {path}")
        return path

    def group(self, terminal, *commands):
        # The shell has no parentheses, but it can run a file
        self.scripts += 1
        path = f"/tmp/script{self.scripts}"
        for i, command in enumerate(commands):
            command = command.replace("\\", "\\\\")
            output, success = terminal.run(
                f'echo "{command}" {">>" if i else ">"} {path}')
            assert success, output
        return f"sh {path}"

    def file_size(self, terminal, name):
        output, success = terminal.run(f"ls -l {name}")
        assert success, output
        return int(output.split()[2])


class RemoteDevice:
    """The commands are the ones of this computer, and go to a device in the network. Together with the class of the
    device, which has the console."""
    mode = Daemon.mode
    reader = Daemon.reader
    variable = Daemon.variable
    verbose_message = Daemon.verbose_message
    leave_command = Target.leave_command
    has_socket_option = True
    has_background_commands = True
    has_redirection = True
    has_kill_without_terminal = False
    is_nuttx = False

    has_echo = Linux.has_echo
    write_command = Linux.write_command
    open_terminal = Linux.open_terminal
    file_size = Linux.file_size
    group = Target.group
    reopen_terminal = Target.reopen_terminal

    def prepare(self, ocre, config):
        """The first argument is the program of this computer, and the second one is the configuration of the device"""
        self.ocre = os.path.abspath(ocre)
        self.system += "-remote"
        # Here, there is a file with keys
        self.has_start_messages = False
        # They are for the shell of the device
        self.examples = ()
        self.directory = None
        self.old_console = b""
        self.written_keys = set()
        self.remote_places = int(
            re.search("^CONFIG_OCRE_REMOTE_MAX_CLIENTS=(.*)", config, re.MULTILINE)[1])
        if "CONFIG_OCRE_REMOTE_WITHOUT_KEY=y\n" not in config:
            self.remote_key = ("test", secrets.token_hex(32))
        # It is known when the device is running
        self.remote_address = "tcp://127.0.0.1:1"

    def write_device_keys(self, *keys):
        """Change which keys the device accepts"""
        self.written_keys.update(key for _, key in keys)
        try:
            self.type_keys(*keys)
        except AssertionError:
            # Its text has what is on the screen
            raise AssertionError(
                "Failed to write the file with the keys") from None

    def type_keys(self, *keys):
        """Create the file with them in the console"""
        raise NotImplementedError

    def write_key(self, file, *keys):
        """Create a file for a client. Returns its path."""
        return write_key_file(os.path.join(self.directory, file), *keys)

    def use_port(self, port, address="127.0.0.1"):
        """This is where the device listens now"""
        self.remote_address = f"tcp://{address}:{port}"
        self.options = f"-H {self.remote_address}"
        if self.remote_key:
            self.options += f" -K {self.write_key('client', self.remote_key)}"
        self.write_command()

    def start(self):
        if not self.directory:
            self.directory = tempfile.mkdtemp(prefix="ocre-cli-")
        super().start()
        # The commands are in other terminals, and the firmware for the users has a log
        self.console.read_in_background()

    def stop(self):
        super().stop()
        if self.directory:
            shutil.rmtree(self.directory)
        if self.failed and self.console:
            text = (self.old_console +
                    self.console.raw).decode(errors="replace")
            for key in self.written_keys:
                text = text.replace(key, "KEY")
            print(f"\nThe console:\n{text}", file=sys.stderr)

    def crash(self, first, second):
        self.console.close()
        # The reason of a failure can be from before the restart
        self.old_console += self.console.raw + b"\n\n*** Restart ***\n\n"
        self.start()
        # "ocre attach" could not restore the terminal
        for terminal in (first, second):
            terminal.type("stty sane -echo\n")
            terminal.synchronize()
        return first, second

    def make_directory(self, terminal, name):
        return super().make_directory(self.console, name)

    def run_without_network(self, terminal, command):
        return self.console.run(command)


class NuttxRemote(RemoteDevice, Nuttx):
    #: Inside of QEMU. The simulator uses the network of this computer, so it takes a free port and tells it.
    port_in_qemu = 7376

    def __init__(self, board, build_dir, published, ocre):
        super().__init__(board, build_dir, published)
        self.has_random_device = False
        self.prepare(ocre, self.config)
        self.has_key_file = False
        if self.is_qemu:
            self.port = Target.choose_port(self)
            i = self.command.index("-netdev") + 1
            ports = f"{self.port}-:{self.port_in_qemu}"
            self.command[i] += f",hostfwd=tcp:127.0.0.1:{ports}"

    def type_keys(self, *keys):
        for i, (name, key) in enumerate(keys):
            output, success = self.console.run(
                f'echo "{name}:{key}" {">>" if i else ">"} /data/ocre.key')
            assert success, output

    def add_user(self):
        # There is no SSH here
        self.password = "none"

    def start_ssh_server(self):
        if self.remote_key and not self.has_key_file:
            self.write_device_keys(
                ("other", secrets.token_hex(32)), self.remote_key)
            self.has_key_file = True
            self.stop_daemon()
            self.start_daemon()
        else:
            self.find_port()

    def start_daemon(self):
        before = len(re.findall(PORT_OF_REMOTE_CONTROL, self.console.raw))
        super().start_daemon()
        # If the message goes to a file, this is the firmware for the users, where the port is always the same
        self.find_port(before + (not self.has_messages_in_file))

    def find_port(self, count=1):
        # In the simulator, this can be another one each time. The daemon writes it after everything else.
        ports = self.console.wait_for_message(PORT_OF_REMOTE_CONTROL, count)
        self.console.forget()
        self.use_port(self.port if self.is_qemu else int(ports[-1]))


class ZephyrRemote(RemoteDevice, Firmware):
    def __init__(self, build_dir, published, ocre):
        super().__init__(build_dir, published)
        # Each command needs one itself
        self.can_take_connections = False
        self.has_key_file = False
        self.prepare(ocre, self.config)

    def type_keys(self, *keys):
        # As the documentation does it. The command adds the bytes at the end.
        self.console.run("fs rm /lfs/ocre.key")
        data = "".join(f"{name}:{key}\n" for name, key in keys).encode()
        for i in range(0, len(data), 16):
            output, success = self.console.run(
                f"fs write /lfs/ocre.key {data[i:i + 16].hex(' ')}")
            assert success, output

    def start_ssh_server(self):
        # There is no SSH here
        if self.remote_key and not self.has_key_file:
            self.write_device_keys(
                ("other", secrets.token_hex(32)), self.remote_key)
            self.has_key_file = True
            self.console.close()
            self.start()
            return
        ports = self.console.wait_for_message(PORT_OF_REMOTE_CONTROL)
        # QEMU forwards the same one
        self.use_port(int(ports[-1]), self.address)


class NuttxBoard(FilesOfUser, Nuttx):
    """The same on a real board, where the images are in the flash"""
    flash = "/data"
    list_command = "ls"
    console_size = SERIAL_PORT_SIZE
    system = "nuttx-board"
    has_connected_button = False
    has_mmio = True
    mmio_range = ALL_ADDRESSES
    ssh_port = 2222
    interface = "wlan0"
    other_interface = "lo"
    # It is free on both boards
    gpio_port = "gpio0"
    gpio_pin = 4
    gpio_name = "gpio4"
    has_gpio_inputs = True
    pulled_levels = {"pull=up": 1, "low,pull=up": 0, "pull=down": 0, "low,pull=down": 1,
                     "low,pull=up,edge=rising": 0, "pull=up,edge=both": 1}
    pins = {**Nuttx.pins,
            "port=gpio0,pin=4": ("", ",out", ",low,pull=up", ",pull=up,edge=both")}
    # The test can run in a container, for example in the Devcontainer. The board only sees the address of the computer.
    knows_clients = False

    # pylint: disable-next=super-init-not-called
    def __init__(self, serial, address, server, certificates, connect, published):
        self.has_https = certificates is not None
        self.has_test_options = not published
        self.has_shared_memory = not published
        self.has_no_shared_memory = published
        self.can_change_name_server = not published and address is not None
        # The firmware for the tests also trusts the authorities of a release, if it has https
        self.has_public_server = address is not None and (
            published or certificates is not None)
        self.has_several_public_servers = self.has_public_server
        self.certificates = certificates
        self.serial = serial
        # The commands that connect it to the network. Without them, the test cannot do this after a restart.
        self.connect_commands = connect
        self.can_crash = address is None or connect is not None
        self.can_change_files = self.can_crash
        if not self.can_crash:
            self.start_delay = None
        self.address = address
        self.has_network = address is not None
        # The console, and SSH
        self.has_two_terminals = self.has_network
        self.server = server
        self.is_qemu = False
        self.scripts = 0
        self.password = None
        self.known_hosts = None
        # start() does it, and a reset ends it
        self.has_connection = True

    def start(self):
        self.console = NuttxSerialTerminal(self.serial)
        self.console_used = False
        self.put_files_aside()
        if not self.has_two_terminals:
            return
        self.connect()
        # The key of the board stays, but this computer should not know it after the test
        # pylint: disable-next=consider-using-with
        self.known_hosts_file = tempfile.NamedTemporaryFile()
        self.known_hosts = self.known_hosts_file.name
        # It can be there from a test that did not finish
        self.console.run("userdel test")
        self.add_user()
        self.start_ssh_server()

    def connect(self):
        if not self.connect_commands:
            return
        for _ in range(3):
            for command in self.connect_commands:
                try:
                    self.console.run(command, timeout=60)
                except AssertionError:
                    # The message would have the password of the network
                    raise AssertionError(
                        "A command for the network does not end") from None
            if f"inet addr:{self.address} " in self.console.run("ifconfig")[0]:
                return
        raise AssertionError("The board does not get its address")

    def start_ssh_server(self):
        # It can also run already, and then the port is in use
        if not self.console.run("pidof dropbear")[1]:
            super().start_ssh_server()

    def crash(self, first, second):
        """There is no network yet, so this only returns the console. open_terminal() does the rest."""
        # NuttX does not stop anything before. The console can be busy.
        (second or first).type("reboot\r")
        (second or first).wait(1)
        if second:
            second.close()
        self.console.close()
        self.console = NuttxSerialTerminal(self.serial)
        self.has_messages_in_file = False
        self.has_connection = False
        return self.console, None

    def open_terminal(self):
        if self.console_used and not self.has_connection:
            self.connect()
            self.start_ssh_server()
            self.has_connection = True
        return super().open_terminal()

    def stop(self):
        """The terminals are already closed. Nobody should be able to log in after the test."""
        if not self.console:
            return
        self.console.close()
        self.console = NuttxSerialTerminal(self.serial)
        try:
            self.put_files_back()
            if self.has_two_terminals and self.password:
                self.run_on_device("userdel test")
        finally:
            self.console.close()

    def delete_tree(self, path):
        self.run_on_device(f"rm -r {path}")


class RemoteBoard(RemoteDevice):
    """A real board that is controlled over its network. Only the console uses the serial port."""
    remote_port = 7376
    remote_key = ("test", secrets.token_hex(32))
    # First it has to connect to the network
    is_faster_than_start = False
    can_leave_network = True
    #: How the board does it
    disconnect_command = None

    def prepare_board(self, ocre, clients):
        self.has_key_file = False
        self.prepare(ocre, f"CONFIG_OCRE_REMOTE_MAX_CLIENTS={clients}\n")

    def wait_for_remote_control(self):
        """It listens before there is a network, but the first packets can be lost"""
        self.use_port(self.remote_port, self.address)
        deadline = time.monotonic() + 60
        while True:
            try:
                socket.create_connection(
                    (self.address, self.remote_port), 5).close()
                return
            except OSError as e:
                if time.monotonic() > deadline:
                    raise AssertionError(
                        f"The remote control does not answer: {e.strerror}") from None
                time.sleep(0.5)

    @contextlib.contextmanager
    def leave_network(self):
        try:
            output, success = self.console.run(
                self.disconnect_command, timeout=60)
            assert success, output
            yield
        finally:
            self.connect()
            self.wait_for_remote_control()

    def restart_board(self):
        """Nothing is stopped before. Returns when the console works again."""
        raise NotImplementedError

    def stop(self):
        """Nobody should be able to control it after the test, except with the keys that it had before"""
        if self.directory:
            shutil.rmtree(self.directory)
        if self.console:
            try:
                key_file = f"{self.flash}/ocre.key"
                # If the start has failed, it can be missing
                if self.written_keys and self.has_file(key_file):
                    self.delete_file(key_file)
                self.put_files_back()
            finally:
                self.console.close()

    def crash(self, first, second):
        self.restart_board()
        # A client only notices it when the board answers again. The test does not wait for this.
        for terminal in (first, second):
            terminal.type("\x03")
        self.connect()
        self.wait_for_remote_control()
        for terminal in (first, second):
            terminal.type("stty sane -echo\n")
            terminal.synchronize()
        return first, second


class NuttxBoardRemote(RemoteBoard, NuttxBoard):
    disconnect_command = f"ifdown {NuttxBoard.interface}"

    # pylint: disable-next=too-many-arguments,too-many-positional-arguments
    def __init__(self, serial, address, server, certs, connect, published, ocre, clients):
        NuttxBoard.__init__(self, serial, address, server,
                            certs, connect, published)
        self.prepare_board(ocre, clients)

    type_keys = NuttxRemote.type_keys
    add_user = NuttxRemote.add_user

    def start_ssh_server(self):
        # There is no SSH here
        if not self.has_key_file:
            self.write_device_keys(
                ("other", secrets.token_hex(32)), self.remote_key)
            self.has_key_file = True
            self.stop_daemon()
            self.start_daemon()
        self.wait_for_remote_control()

    def restart_board(self):
        self.console.type("reboot\r")
        self.console.wait(1)
        self.console.close()
        self.console = NuttxSerialTerminal(self.serial)
        self.has_messages_in_file = False


class ZephyrBoardRemote(RemoteBoard, Board):
    disconnect_command = "wifi disconnect"

    # pylint: disable-next=too-many-arguments,too-many-positional-arguments
    def __init__(self, serial, address, server, certs, connect, published, ocre, clients):
        Board.__init__(self, serial, address, server,
                       certs, connect, published)
        # Each command needs one itself
        self.can_take_connections = False
        self.prepare_board(ocre, clients)

    type_keys = ZephyrRemote.type_keys

    def start(self):
        self.directory = tempfile.mkdtemp(prefix="ocre-cli-")
        self.console = SerialTerminal(self.serial)
        self.put_files_aside()
        self.write_device_keys(
            ("other", secrets.token_hex(32)), self.remote_key)
        # It only looks for the file when it starts
        self.restart_board()
        self.connect()
        self.wait_for_remote_control()

    def restart_board(self):
        self.console.type("kernel reboot\r")
        self.console.wait(1)
        self.console.close()
        self.console = SerialTerminal(self.serial)
