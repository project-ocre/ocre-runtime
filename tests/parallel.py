# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Several programs at the same time, for the tests that mostly wait for something"""

import signal
import subprocess
import sys
import threading
import time
import unittest

# After Ctrl-C or SIGTERM, how long they can take to remove their files and to end what they have started
END_SECONDS = 60


class Interrupted(BaseException):
    """A signal has to end the tests"""


class Runner(unittest.TextTestRunner):
    """Knows the result of the tests that run now"""
    result = None

    def _makeResult(self):
        Runner.result = super()._makeResult()
        return Runner.result


def run_tests(arguments, **options):
    """The same as unittest.main(), but Ctrl-C and SIGTERM end the test that runs now, and then still remove everything
    that the tests have started"""
    # A program in the background ignores Ctrl-C, which is for another one
    signals = [number for number in (signal.SIGINT, signal.SIGTERM)
               if signal.getsignal(number) != signal.SIG_IGN]

    def interrupt(number, _):
        # Another one must not interrupt what removes everything. With SIG_IGN, new programs would ignore it too.
        for other in signals:
            signal.signal(other, lambda *_: None)
        if Runner.result:
            # No more tests, and also not the rest of a test with subtests
            Runner.result.failfast = True
            Runner.result.stop()
        raise Interrupted(signal.Signals(number).name)

    for number in signals:
        signal.signal(number, interrupt)
    try:
        # The class, and not an object, so the options of the user work
        return unittest.main(argv=[sys.argv[0], *arguments], verbosity=2, exit=False, testRunner=Runner, **options)
    except Interrupted as error:
        # It came between two tests, or before the first one
        sys.exit(f"Interrupted by {error}")
    finally:
        # Usually, there is nothing left.
        unittest.doModuleCleanups()


def run(commands, output, see=lambda name, line: None):
    """Run these programs, which are the arguments of each one by its name. Each line that one of them writes comes at
    once, with this name before it, and see() gets it too. Returns the exit status of each one, which is negative after a
    signal. If this process has to end, they end too."""
    lock = threading.Lock()
    processes = {}
    threads = []
    failures = []
    # Only remember a signal. An exception could come at any place, also while the programs are ended.
    received = []

    def show(name, stream):
        for line in stream:
            with lock:
                try:
                    if not failures:
                        see(name, line)
                        print(f"{name}| {line}", end="",
                              file=output, flush=True)
                except Exception as error:  # pylint: disable=broad-exception-caught
                    # Nobody reads the output anymore, or the disk is full. Still read the rest, or the programs would
                    # wait and not end.
                    failures.append(error)

    def end():
        deadline = time.monotonic() + END_SECONDS
        for process in processes.values():
            if process.poll() is None:
                # After Ctrl-C in a terminal, they got it too, and ignore this
                process.terminate()
        for process in processes.values():
            try:
                process.wait(max(0, deadline - time.monotonic()))
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        # At least a moment for what they wrote before they were killed. If something that they have started still has
        # the output open, it does not end.
        deadline = max(deadline, time.monotonic() + 1)
        for thread in threads:
            thread.join(max(0, deadline - time.monotonic()))

    # A program in the background ignores Ctrl-C, which is for another one
    old_actions = {number: signal.getsignal(number) for number in (signal.SIGINT, signal.SIGTERM)
                   if signal.getsignal(number) != signal.SIG_IGN}
    for number in old_actions:
        signal.signal(number, lambda number, _: received.append(number))
    try:
        for name, command in commands.items():
            process = subprocess.Popen(
                command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                errors="replace")
            processes[name] = process
            thread = threading.Thread(
                target=show, args=(name, process.stdout), daemon=True)
            thread.start()
            threads.append(thread)
        for thread in threads:
            while thread.is_alive() and not failures and not received:
                thread.join(0.1)
        if not failures and not received:
            # They have closed their output, but can still run
            for process in processes.values():
                while process.poll() is None and not received:
                    time.sleep(0.01)
    finally:
        end()
        # Python aborts if it ends while a thread prints, so now they stop with it
        with lock:
            failures.append(None)
        for number, action in old_actions.items():
            signal.signal(number, action)
    if received:
        sys.exit(128 + received[0])
    if failures[0]:
        raise failures[0]
    return {name: process.returncode for name, process in processes.items()}
