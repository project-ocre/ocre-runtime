#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

import sys
sys.path.append("../..")

import testlib  # noqa: E402


def main():
    serial_conn, pex = testlib.setup('/dev/ttyACM0')

    print("Cleaning up container hello-world")
    removed = testlib.remove_container(pex, "hello-world")
    testlib.full_exit(serial_conn, 0 if removed else 1)


if __name__ == "__main__":
    main()
