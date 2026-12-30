# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

import re
import serial
import sys
import pexpect
import pexpect.fdpexpect
from typing import Tuple

shell_prompt = "ocre:~$"
# For pexpect, which takes a regular expression
shell_prompt_pattern = re.escape(shell_prompt)
bu585_base_url = "http://ocre-b-u585i.lfedge.iol.unh.edu:8000"


def setup(device_filepath: str) -> Tuple[serial.Serial, pexpect.fdpexpect.fdspawn]:
    conn = serial.Serial(device_filepath, 115200, timeout=10)
    conn.reset_input_buffer()
    conn.reset_output_buffer()
    pex = pexpect.fdpexpect.fdspawn(conn.fileno())

    return (conn, pex)


def run_command(pex: pexpect.fdpexpect.fdspawn, command: str) -> Tuple[bool, str]:
    """If the prompt came back, and the output"""
    pex.write(f"{command}\n".encode())
    expect_index = pex.expect([shell_prompt_pattern, pexpect.TIMEOUT], 30)
    return expect_index == 0, bytes(pex.before).decode(errors='ignore')


def has_container(listing: str, name: str) -> bool:
    """The first column of `ocre ps` is the name. The last one is the image, which can be the same word."""
    return any(line.split("\t")[0].strip() == name for line in listing.splitlines())


def remove_container(pex: pexpect.fdpexpect.fdspawn, name: str) -> bool:
    """It stays on the board after a restart, and then its name cannot be used again"""
    _, runtime_output = run_command(pex, "ocre ps")
    if (has_container(runtime_output, name)):
        runtime_output += run_command(pex, f"ocre rm {name}")[1]
    finished, containers = run_command(pex, "ocre ps")
    format_runtime_output(runtime_output + containers, "Cleanup")
    # The header shows that it is the list
    if (not finished or "STATUS" not in containers or has_container(containers, name)):
        print(f"Failed to remove the container {name}")
        return False
    return True


def full_exit(conn: serial.Serial, status: int):
    conn.reset_input_buffer()
    conn.reset_output_buffer()
    conn.close()
    sys.exit(status)


def format_runtime_output(runtime_output: str, section: str) -> None:
    print(f"""
========== {section} runtime output ==========
{runtime_output}
==========--------------------------==========
""")
    return
