# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Every reason to skip a test, in one list. If a target does not have something, and it is not here, the test fails.

The names are the ones that needs() uses in test_cli.py. targets.py describes them.
"""

THIS_COMPUTER = ("daemonless", "daemon", "daemon-tcp", "daemon-key")
LINUX = (*THIS_COMPUTER, "oci")
ZEPHYR = ("zephyr-sim", "zephyr-qemu", "zephyr-board")
NUTTX = ("nuttx-sim", "nuttx-qemu", "nuttx-board")
BOARDS = ("zephyr-board", "nuttx-board",
          "zephyr-board-remote", "nuttx-board-remote")
# A firmware with the commands of its shell, and with the ones of another computer
SHELLS = ZEPHYR + NUTTX
NUTTX_REMOTE = ("nuttx-sim-remote", "nuttx-qemu-remote", "nuttx-board-remote")
ZEPHYR_REMOTE = ("zephyr-sim-remote", "zephyr-board-remote")
REMOTE = NUTTX_REMOTE + ZEPHYR_REMOTE
FIRMWARE = SHELLS + REMOTE

PINS_OF_DAEMON = "The daemon does not see the pins. It is the one of the target 'daemon'."
NEEDS_SIMULATED_PINS = "This needs the pins of gpio_sim.sh, which changes the kernel"

# What the test does not have, where, and why
SKIPS = (
    ("can_cut_network", ("daemonless", "daemon", "oci", *FIRMWARE),
     "The targets 'daemon-tcp' and 'daemon-key' test it"),
    ("can_change_files", FIRMWARE,
     "The image and the mounts are only read when the container is created"),
    ("can_change_files", ("oci",),
     "The daemon is the one of the target 'daemon'"),
    ("can_change_pins", ("oci", *FIRMWARE),
     "Only the kernel of Linux has pins that this computer can change. test_gpio_button is for the firmware."),
    ("can_signal_processes", FIRMWARE,
     "The containers are threads, and not processes"),
    ("can_signal_processes", ("oci",),
     "The processes are in the OCI container. The target 'daemon' has the same ones."),
    ("examples", ("oci",),
     "The daemon does not see the files in /tmp and the devices of this computer"),
    ("examples", REMOTE,
     "They have commands of the shell of the device, which the target without --remote runs"),
    ("flash_file", LINUX, "There is no flash"),
    ("flash_file", ("zephyr-qemu", *BOARDS),
     "The test cannot read the flash. The simulators have the same code."),
    ("gpio_port", ("oci",), PINS_OF_DAEMON),
    ("gpio_port", NUTTX + NUTTX_REMOTE,
     "NuttX has a name for each pin, and no ports"),
    ("gpio_port", ("zephyr-board", "zephyr-board-remote"),
     "Pin 0 can be the one of the serial port"),
    ("has_connected_button", (*LINUX, *ZEPHYR, *ZEPHYR_REMOTE, "nuttx-board",
                              "nuttx-board-remote"),
     "Only the simulators of NuttX have a button that a container can press"),
    ("has_engine_messages_in_log", FIRMWARE,
     "The messages of the runtime engine are in the console"),
    ("has_engine_messages_in_log", ("oci",),
     "The daemon is the one of the target 'daemon'"),
    ("has_exclusive_udp_ports", ("nuttx-sim", "nuttx-sim-remote"),
     "This simulator creates every socket with SO_REUSEADDR. This is an error of NuttX"),
    ("has_gpio_inputs", ("oci",), PINS_OF_DAEMON),
    ("has_gpio_inputs", ("zephyr-qemu", "zephyr-board", "zephyr-board-remote", *NUTTX, *NUTTX_REMOTE),
     "Of the firmware, only the simulator of Zephyr has pins that can be an output, and then an input"),
    ("has_kill_without_terminal", (*LINUX, *NUTTX, *REMOTE),
     "There, the end of a terminal does not depend on the command that runs in it"),
    ("has_linux_devices", ("oci", *FIRMWARE),
     "The example uses a serial port of this computer"),
    ("has_localhost", ("oci", "zephyr-qemu", "zephyr-board", "zephyr-board-remote", *NUTTX, *NUTTX_REMOTE),
     "There, 'localhost' is not this computer, or the system does not know this name"),
    ("has_mmio", ("oci",),
     "The daemon is the one of the target 'daemon'"),
    ("has_mmio", ("zephyr-sim", "zephyr-board", *NUTTX, *REMOTE),
     "The test needs the registers of the board mps2, which is in QEMU"),
    ("has_no_interfaces", (*LINUX, "zephyr-qemu", "zephyr-board", "zephyr-board-remote", *NUTTX, *NUTTX_REMOTE),
     "The system can choose the network interface, and other tests check this"),
    ("has_other_context", ("oci", *FIRMWARE),
     "There is only one working directory"),
    ("has_preemption", ("zephyr-sim", "zephyr-sim-remote"),
     "In this simulator, no time passes while a program runs. So nothing can interrupt it."),
    ("has_proxy", FIRMWARE, "The download of a firmware has no option for a proxy"),
    ("has_foreground_input", (*ZEPHYR, *ZEPHYR_REMOTE),
     "On Zephyr, a container only has an input with -d -i and ocre attach"),
    ("has_random_device", (*LINUX, *ZEPHYR, *REMOTE, "nuttx-sim", "nuttx-board"),
     "Only QEMU with NuttX gets its random numbers from a device that can be missing. The test uses its shell."),
    ("has_redirection", ZEPHYR,
     "The shell of Zephyr has no pipes and no redirection"),
    ("has_shutdown", FIRMWARE,
     "Nothing tells a firmware that the power goes away"),
    ("has_socket_option", ("daemonless", *SHELLS),
     "Only the command for the daemon of Linux and for other systems has the option -H"),
    ("has_udp", ("zephyr-board", "zephyr-board-remote"),
     "The firmware for the boards does not have the files for UDP yet"),
    ("has_users", ("oci", *FIRMWARE),
     "There is only one user"),
    ("has_workdir_option", ("daemon", "daemon-tcp", "daemon-key", "oci", *FIRMWARE),
     "Only the command without a daemon chooses the working directory"),
    ("interface", ("oci",),
     "The name depends on Docker and Podman"),
    ("interface", ("zephyr-sim", "zephyr-sim-remote"),
     "It uses the sockets of this computer, and they do not have this option on Zephyr"),
    ("interface", ("zephyr-board", "zephyr-board-remote"),
     "The name depends on the board"),
    ("is_nuttx", LINUX + ZEPHYR + REMOTE,
     "Only on NuttX, the daemon is a program that the user starts in the shell"),
    ("keeps_images", ("zephyr-qemu",),
     "The flash of this QEMU is only in its memory"),
    ("led", ("oci",), PINS_OF_DAEMON),
    ("name_server_port", (*LINUX, "zephyr-sim", "zephyr-board", *NUTTX, *REMOTE),
     "The name server is the one of the computer or of the network, and the test cannot choose it"),
    ("other_interface", ("oci",),
     "The name depends on Docker and Podman"),
    ("other_interface", ZEPHYR + ZEPHYR_REMOTE,
     "The test only knows one interface"),
    ("pins", ("oci",), PINS_OF_DAEMON),
    ("remote_address", ("daemonless", "daemon", "oci", *SHELLS),
     "The commands do not go through the network. The targets 'daemon-tcp' and 'daemon-key', and --remote are for this."),
    ("remote_key", ("daemonless", "daemon", "daemon-tcp", "oci", *SHELLS),
     "There is no key. The target 'daemon-key' has one."),
    ("start_delay", LINUX,
     "The containers start at once. test_start_at_boot checks it."),
    ("start_delay", ("zephyr-qemu",),
     "The flash of this QEMU is only in its memory, so there are no containers after a restart"),
    ("variable", SHELLS,
     "The shell has no environment variables"),
)

# The same, but it depends on the board or on the computer. So these tests can also run.
SOMETIMES = (
    ("can_change_pins", THIS_COMPUTER, NEEDS_SIMULATED_PINS),
    ("can_cut_network", ("daemon-tcp", "daemon-key"),
     "This needs iptables and the permission NET_ADMIN. CI has neither, so run it before a change of the timeouts."),
    ("can_crash", BOARDS,
     "After a restart, somebody has to connect the board to the network. This needs --connect."),
    ("gpio_port", THIS_COMPUTER, NEEDS_SIMULATED_PINS),
    ("has_gpio_inputs", THIS_COMPUTER, NEEDS_SIMULATED_PINS),
    ("has_https", BOARDS, "This needs --certificates"),
    ("has_mmio", THIS_COMPUTER,
     "This needs OCRE_TEST_REGISTERS, and is only for a virtual machine"),
    ("has_network", BOARDS, "This needs --address"),
    ("has_public_server", LINUX + FIRMWARE,
     "Only for the firmware for the users, with --published"),
    ("has_two_terminals", BOARDS,
     "The second terminal needs --address"),
    ("has_wasi_sdk", LINUX + FIRMWARE,
     "It compiles the examples. The computers of CI have it, but not the ones that build the OCI image."),
    ("led", THIS_COMPUTER, NEEDS_SIMULATED_PINS),
    ("other_interface", (*THIS_COMPUTER, "nuttx-sim", "nuttx-sim-remote"),
     "This computer can have no other one"),
    ("pins", THIS_COMPUTER, NEEDS_SIMULATED_PINS),
    ("remote_key", REMOTE,
     "The firmware can be built with OCRE_REMOTE_WITHOUT_KEY"),
    ("start_delay", BOARDS, "As can_crash"),
)

# Only for a firmware that is built as for the users, with --published
PUBLISHED = (
    ("has_https", FIRMWARE,
     "It only trusts public authorities, and not the ones of the test. test_public_server checks it."),
    ("has_mmio", ("zephyr-qemu",),
     "It does not have the driver"),
    ("has_test_options", FIRMWARE,
     "It does not have them"),
    ("has_udp", FIRMWARE,
     "It does not have the files for UDP yet"),
    ("name_server_port", ("zephyr-qemu",),
     "It asks the DNS server of QEMU"),
)


def compare(target, missing, published):
    """missing: the names that the target does not have. Returns what is different from the lists."""
    reasons = SKIPS + PUBLISHED if published else SKIPS
    allowed = {name for name, names, _ in reasons if target in names}
    sometimes = {name for name, names, _ in SOMETIMES if target in names}
    return [f"{target} does not have {name}. If this is right, add the reason to skips.py."
            for name in sorted(missing - allowed - sometimes)] + [
                f"{target} has {name}, so remove it from skips.py"
                for name in sorted(allowed - missing)]
