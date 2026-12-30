<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Tests on real hardware

This page is for those who maintain the tests that CI runs on a real board, the `b_u585i_iot02a` with Zephyr. The workflow
`/.github/workflows/hardware-bu585.yml` builds a sample, flashes it, and then a test group checks its output on the serial
port.

These tests are currently disabled in CI, because the runner with the board is offline.

To test a change on your own board, use the [end-to-end tests](../docs/contributing/tests/EndToEndTests.md#on-a-real-board) instead. They
work with more boards, and also with NuttX.

## Overview

In the Ocre testing framework, the execution is comprised of test groups, test suites, and test cases.

Test groups represent a group of test suites which have the same environmental prerequisites, and require a
common setup and teardown process, e.g. the Flash Validation test group requires that the DUT board has been
flashed with Ocre. Test groups will block each other on failure, meaning that if a test group
fails, all subsequent test groups will be skipped.

Test suites act as a way to logically split up test cases. For instance, in a test group for container workloads,
Test suite A might contain testcases for single container workloads, and test suite B might contain testcases for
multi-container workloads. Test suites are non blocking on one another on failure.

Test cases are the individual tests, and are literally a python or bash script (or any other language) which runs
some arbitrary code according to the test plan, and then exits / returns an exit code of 0 on success and 1 on
failure.

## The test groups

Each test group is a directory in `/tests_hw/groups/`:

| Group | What must be on the board | What it checks |
|-------|---------------------------|----------------|
| `mini` | The `mini` sample | The output of the sample |
| `demo` | The `demo` sample | The output of each step of the sample |
| `daemonless-helloWorld` | The `firmware` sample, with the image `hello-world` | It creates and starts a container with the `ocre` command, and checks its output |
| `daemonless-webserverComplex` | The `firmware` sample, with the image `webserver-complex` and a network | It sends HTTP requests to the server in the container |
| `flashValidation` | A firmware that prints `Hello World from Ocre!` | The output. The workflow does not use this group |

The names with `daemonless` are old. These two groups test the [monolithic mode](../docs/using/modes/monolithic.md), and not [daemonless](../docs/using/modes/daemonless.md), which is only for Linux.

## Running a test group

Flash the firmware of the group first. The workflow has the commands for this. Then run the group from the `tests_hw`
directory, with its name:

```sh
cd tests_hw
bash beginTests.sh mini
cat /tmp/mini.log
```

The command prints if the group passed, and fails if a test case, the setup or the cleanup failed. The output of the scripts is in
`/tmp/<group>.log`.

This needs `jq`, and Python with the packages `pyserial`, `pexpect` and `requests`. The test cases use the serial port
`/dev/ttyACM0`. The address of the board for the HTTP requests is in `testlib.py`.

## Adding test groups, test suites, and test cases

To add a test group, you must create a new directory under the /tests_hw/groups/ dir, named after the new test group. Then,
add a config.json file in the directory according to the format given below. Finally, add a step to the
/.github/workflows/hardware-bu585.yml file which runs the beginTests.sh against your new test group.

To add a new testcase, place its script file under a testgroup dir, and add an entry to `test_cases` in the config.json
of this group. Without the entry, it never runs. The script must exit with 0 on success and 1 on failure.

```json
{
  "name": "Name of test group",
  "description": "Helpful description of the test group",
  "setup": [
    {
      "name": "Name of script",
      "exec": "execution command"
    }
  ],
  "test_suites": [
    {
      "name": "Name of test suite",
      "description": "Quick description",
      "test_cases": [
        {
          "name": "Name of test case",
          "description": "Quick description",
          "exec": "execution command"
        }
      ]
    }
  ],
  "cleanup": [
    {
      "name": "Name of script",
      "exec": "execution command"
    }
  ]
}
```

Execution commands are run with `bash -c "execution command"`, in the directory of the test group.
